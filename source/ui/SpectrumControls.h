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
// kParamDeltaMode (read-only) so they follow the Level / Residual / Fit switch.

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
    quieter. Each colour is one path of the polygons from ui::forEachBandPolygon (tested there).
    x(i): position of point i. stems(i), ref(i): levels in dB. y(dB): vertical position. */
template <typename X, typename S, typename R, typename Y>
void fillDeltaBand(IGraphics& g, std::size_t count, X x, S stems, R ref, Y y)
{
  for (const bool louder : {true, false})
  {
    bool any = false;
    g.PathClear();
    ui::forEachBandPolygon(count, x, stems, ref, y, louder, [&](const ui::BandPoint* p, int n) {
      g.PathMoveTo(p[0].x, p[0].y);
      for (int k = 1; k < n; k++)
        g.PathLineTo(p[k].x, p[k].y);
      g.PathClose();
      any = true;
    });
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

/** What the Spectrum view and its history show: kParamDeltaMode, read from a linked control's normalised value. */
enum class DeltaView { Level, Residual, Fit };
inline DeltaView deltaView(double normalised) { return normalised < 0.25 ? DeltaView::Level : normalised < 0.75 ? DeltaView::Residual : DeltaView::Fit; }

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
/** The notice a view shows instead of (or over) its data, or nullptr. `side`: the side is analysed. */
inline const char* referenceNotice(bool refPresent, float refPeakDb, float stemsPeakDb, bool side)
{
  if (!refPresent)
    return "No reference connected: route the reference mix to SANE's sidechain input";
  const bool refSilent = refPeakDb < analysis::kDeltaGateDb, stemsSilent = stemsPeakDb < analysis::kDeltaGateDb;
  if (side && refSilent && stemsSilent)
    return "No side signal: left and right are identical in both inputs (mono)";
  if (refSilent && !stemsSilent)
    return side ? "The reference has no side signal (mono)" : "Reference input is silent";
  return nullptr;
}

inline const char* referenceNotice(const DisplayFrame& f)
{
  return referenceNotice(f.refPresent, *std::max_element(f.refDb.begin(), f.refDb.end()),
                         *std::max_element(f.stemsDb.begin(), f.stemsDb.end()), f.side);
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
  static constexpr float kFitRangeDb = 24.f; ///< fit view: +-this many dB

  SpectrumOverlayControl(const IRECT& bounds, int modeParamIdx)
  : IControl(bounds, modeParamIdx)
  {
    // Takes the mouse only for the hover readout; clicks do nothing.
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
    const detail::DeltaView mode = detail::deltaView(GetValue());
    const bool residualMode = mode == detail::DeltaView::Residual;
    const auto& f = mFrame;

    if (mode == detail::DeltaView::Fit)
    {
      DrawFitView(g, legend, plot);
      return;
    }
    DrawGrid(g, plot);

    const auto x = [&](std::size_t i) { return spectrumPointX(i, plot.L, plot.W()); };
    const auto y = [&](float db) { return spectrumLevelY(db, plot.T, plot.H(), kTopDb, kBottomDb); };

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

    Row rows[kMaxRows];
    int n = 0;
    const auto add = [&](Rgba colour, const char* label, const char* fmt = "", double v = 0.0) {
      std::snprintf(rows[n].label, sizeof(rows[n].label), "%s", label);
      std::snprintf(rows[n].value, sizeof(rows[n].value), fmt, v);
      rows[n++].colour = colour;
    };
    char freq[32];
    add(palette::gridLabel, FreqText(i, freq, sizeof(freq)));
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
    DrawReadoutBox(g, plot, xp, rows, n);
  }

  // Rows of the hover box: a label on the left and, where there is one, a value right-aligned in a
  // column, so the numbers line up. Rows without a value (the frequency, notices) span the box.
  struct Row
  {
    char label[32];
    char value[32];
    Rgba colour;
  };
  static constexpr int kMaxRows = 5;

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
  static void DrawReadoutBox(IGraphics& g, const IRECT& plot, float xp, const Row* rows, int n)
  {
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
      if (f.stemsDb[i] < analysis::kDeltaGateDb && f.refDb[i] < analysis::kDeltaGateDb)
        return 0.f;
      return fitVisibility(analysis::levelDeltaDb(f.stemsDb[i], f.refDb[i])) *
             detail::levelVisibility(std::max(f.stemsDb[i], f.refDb[i]));
    };

    // Grid: frequency, and the fit every 12 dB with 0 stronger.
    detail::drawFreqGrid(g, plot, mRECT.B);
    const IText dbText = detail::labelText(EAlign::Far, EVAlign::Middle);
    char buf[16];
    for (float db = kFitRangeDb; db >= -kFitRangeDb; db -= 12.f)
    {
      IColor c = toIColor(palette::grid);
      if (db == 0.f)
        c.A = std::min(255, c.A * 3);
      g.DrawLine(c, plot.L, y(db), plot.R, y(db));
      std::snprintf(buf, sizeof(buf), db == 0.f ? "0" : "%+.0f", db);
      g.DrawText(dbText, buf, IRECT(mRECT.L, y(db) - 7.f, plot.L - 5.f, y(db) + 7.f));
    }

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
      g.DrawLine(IColor(140, 255, 255, 255), xp, plot.T, xp, plot.B);
      Row rows[kMaxRows];
      int n = 0;
      const auto add = [&](Rgba colour, const char* label, const char* fmt = "", double v = 0.0) {
        std::snprintf(rows[n].label, sizeof(rows[n].label), "%s", label);
        std::snprintf(rows[n].value, sizeof(rows[n].value), fmt, v);
        rows[n++].colour = colour;
      };
      char freq[32];
      add(palette::gridLabel, FreqText(i, freq, sizeof(freq)));
      if (weight(i) <= 0.f && f.stemsDb[i] < analysis::kDeltaGateDb && f.refDb[i] < analysis::kDeltaGateDb)
        add(palette::gridLabel, "Both silent");
      else
      {
        const float share = analysis::levelDeltaDb(f.stemsDb[i], f.refDb[i]);
        add(palette::stemsLine, "Level:", "%+.1f dB", share);
        if (fitVisibility(share) <= 0.f)
          add(palette::gridLabel, "Too small a part to judge");
        else
        {
          const float fit = f.fitDb[i];
          add(std::fabs(fit) < 0.05f ? palette::gridLabel : fit > 0.f ? palette::historyLouder : palette::historyQuieter, "Fit:",
              std::fabs(fit) >= analysis::kFitLimitDb ? "%+.0f dB or more" : "%+.1f dB", fit);
          g.FillCircle(toIColor(palette::stemsLine), xp, y(fit), 3.f);
        }
      }
      DrawReadoutBox(g, plot, xp, rows, n);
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
  , mFit(kColumns * kRows, 0.f)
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
    std::fill(mLevelDelta.begin(), mLevelDelta.end(), 0.f);
    std::fill(mResidualRel.begin(), mResidualRel.end(), analysis::kSpectrumFloorDb);
    std::fill(mLevel.begin(), mLevel.end(), -200.f);
    std::fill(mPhaseDev.begin(), mPhaseDev.end(), 0.f);
    std::fill(mCoherence.begin(), mCoherence.end(), 0.f);
    std::fill(mFit.begin(), mFit.end(), 0.f);
    mWriteCol = 0;
    RecolorAll();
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
        mFit[idx] = f.fitDb[p];
      }
      else
      {
        mLevelDelta[idx] = 0.f;
        mResidualRel[idx] = analysis::kSpectrumFloorDb;
        mLevel[idx] = -200.f;
        mPhaseDev[idx] = 0.f;
        mCoherence[idx] = 0.f;
        mFit[idx] = 0.f;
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
    const detail::DeltaView was = detail::deltaView(GetValue());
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

  enum class Mode { Level, Residual, Phase, Fit };
  Mode CurrentMode() const
  {
    if (mPhaseMode)
      return Mode::Phase;
    switch (detail::deltaView(GetValue()))
    {
      case detail::DeltaView::Residual: return Mode::Residual;
      case detail::DeltaView::Fit: return Mode::Fit;
      case detail::DeltaView::Level: break;
    }
    return Mode::Level;
  }

  void RecolorColumn(int col)
  {
    const Mode mode = CurrentMode();
    for (int r = 0; r < kRows; r++)
    {
      const std::size_t idx = Index(col, r);
      Rgba c;
      switch (mode)
      {
        case Mode::Phase: c = phaseColor(mPhaseDev[idx], mCoherence[idx], mLevel[idx]); break;
        case Mode::Residual: c = residualColor(mResidualRel[idx], mLevel[idx]); break;
        case Mode::Fit: c = fitColor(mFit[idx], mLevelDelta[idx], mLevel[idx]); break;
        case Mode::Level: c = deltaColor(mLevelDelta[idx], mLevel[idx]); break;
      }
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
      case Mode::Fit: return fitColor(f.fitDb[p], analysis::levelDeltaDb(f.stemsDb[p], f.refDb[p]), level);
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
  std::vector<float> mLevelDelta, mResidualRel, mLevel, mPhaseDev, mCoherence, mFit; // per cell, row-major (kRows x kColumns)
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

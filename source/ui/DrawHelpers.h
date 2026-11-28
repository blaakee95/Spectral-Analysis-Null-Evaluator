#pragma once

// Drawing helpers shared by SANE's views: text, axes and grids, filled curves, the legend, notices,
// and the colours of signed readouts. The views' own layout and data live in their headers.

#include "IControl.h"
#include "dsp/analysis/SpectrumAnalyzer.h"
#include "ui/ColorMaps.h"
#include "ui/SpectrumGeometry.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <initializer_list>

namespace sane::ui
{
using namespace iplug;
using namespace iplug::igraphics;

inline IColor toIColor(Rgba c) { return IColor(c.a, c.r, c.g, c.b); }

/** The editor's font, as loaded by SANE's layout. */
inline constexpr const char* kFont = "Roboto-Regular";

namespace detail
{
// Layout shared by the views: a gutter on the left for the value labels, a row at the bottom for the
// frequency or time labels, and a small margin on the right. History strips leave room for their
// colour scale on the right instead.
inline constexpr float kAxisGutter = 34.f;
inline constexpr float kBottomLabels = 18.f;
inline constexpr float kRightMargin = 4.f;
inline constexpr float kStripTop = 4.f;
inline constexpr float kStripScaleWidth = 62.f;
inline constexpr float kStripLegendWidth = 58.f;

/** A view's plot area: `bounds` less the label gutter, the bottom labels and `top` (the view's legend rows). */
inline IRECT plotRect(const IRECT& bounds, float top)
{
  return bounds.GetReducedFromLeft(kAxisGutter).GetReducedFromRight(kRightMargin).GetReducedFromTop(top).GetReducedFromBottom(kBottomLabels);
}

/** A history strip's plot area, with room on the right for its colour scale. */
inline IRECT stripRect(const IRECT& bounds)
{
  return bounds.GetReducedFromLeft(kAxisGutter).GetReducedFromRight(kStripScaleWidth).GetReducedFromTop(kStripTop).GetReducedFromBottom(kBottomLabels);
}

/** A history strip's colour scale, at the right of `bounds`, level with the strip. */
inline IRECT stripLegendRect(const IRECT& bounds)
{
  return bounds.GetFromRight(kStripLegendWidth).GetReducedFromBottom(kBottomLabels).GetReducedFromTop(kStripTop);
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

inline IText labelText(EAlign align, EVAlign valign) { return IText(11.f, toIColor(palette::gridLabel), kFont, align, valign); }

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

/** Horizontal grid lines across `plot` at `from`, `from - step`, ... down to `to`, each labelled at the
    left between `labelLeft` and the plot. y(v): vertical position of value v. `signedLabels`: "+12" and
    "-12" (0 as "0"); otherwise "12", "-12". `emphasiseZero`: the 0 line is drawn stronger. */
template <typename Y>
void drawValueAxis(IGraphics& g, const IRECT& plot, float labelLeft, float from, float to, float step, Y y, bool signedLabels, bool emphasiseZero)
{
  const IColor gridColor = toIColor(palette::grid);
  const IText text = labelText(EAlign::Far, EVAlign::Middle);
  char buf[16];
  for (float v = from; v >= to; v -= step)
  {
    const float yp = y(v);
    IColor c = gridColor;
    if (emphasiseZero && v == 0.f)
      c.A = std::min(255, c.A * 3);
    g.DrawLine(c, plot.L, yp, plot.R, yp);
    std::snprintf(buf, sizeof(buf), signedLabels && v != 0.f ? "%+.0f" : "%.0f", v);
    g.DrawText(text, buf, IRECT(labelLeft, yp - 7.f, plot.L - 5.f, yp + 7.f));
  }
}

/** The capture cursor: a white vertical line. */
inline void drawCursorLine(IGraphics& g, float x, float top, float bottom, float thickness)
{
  g.DrawLine(COLOR_WHITE, x, top, x, bottom, nullptr, thickness);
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

/** The legend of the views that show both inputs: the reference's gray fill and the stems' yellow line. */
inline void drawInputsLegend(IGraphics& g, const IRECT& area)
{
  drawLegend(g, area, {LegendItem{LegendItem::Kind::Fill, palette::referenceFill, kLegendReference, palette::referenceLine},
                       LegendItem{LegendItem::Kind::Line, palette::stemsLine, kLegendStems}});
}

/** The notice a view shows instead of (or over) its data, or nullptr: no sidechain, or a silent reference
    with live stems. `side`: the side is analysed. */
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

inline const char* referenceNotice(const analysis::DisplayFrame& f)
{
  return referenceNotice(f.refPresent, *std::max_element(f.refDb.begin(), f.refDb.end()),
                         *std::max_element(f.stemsDb.begin(), f.stemsDb.end()), f.side);
}

inline void drawNotice(IGraphics& g, const IRECT& plot, const char* notice)
{
  if (notice)
    g.DrawText(IText(15.f, toIColor(palette::gridLabel), kFont), notice, plot.GetFromTop(40.f));
}

/** Colour of a signed readout: gray within +-`threshold`, red at or above it, blue at or below its negative. */
inline Rgba signedColour(double value, double threshold)
{
  return value >= threshold ? palette::historyLouder : value <= -threshold ? palette::historyQuieter : palette::gridLabel;
}

/** A timing offset in milliseconds (0 when the sample rate is unknown). */
inline double lagMs(int lagSamples, float sampleRate) { return sampleRate > 0.f ? 1000.0 * lagSamples / sampleRate : 0.0; }
} // namespace detail
} // namespace sane::ui

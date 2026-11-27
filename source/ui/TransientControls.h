#pragma once

// Transient views, fed TransientChunks from SANE::OnIdle (live) or a capture (ICaptureView):
//   TransientControl         - envelopes over a time window: reference as a gray fill, stems as a yellow
//                              line, the gap red (stems louder) or blue (softer), with onset markers
//                              labelled with their attack difference. Live: the last 2 s, scrolling.
//                              Capture: a zoomable window (50 ms .. 30 s) centred on the cursor, with
//                              the selected hit's numbers; click to move the cursor, wheel or -/+ to zoom.
//   TransientHistoryControl  - onsets as bars: up/red = sharper attack, down/blue = softer, with a dot
//                              where there's pre-echo. Live: the last 8 s. Capture: +-4 s around the cursor.

#include "dsp/analysis/TransientAnalyzer.h"
#include "ui/CaptureView.h"
#include "ui/SpectrumControls.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <vector>

namespace sane::ui
{
/** Message tag for a TransientChunk. */
inline constexpr int kMsgTagTransientChunk = 2;

/** Envelope blocks and onsets gathered during one OnIdle tick. Plain data, sent by value. */
struct TransientChunk
{
  static constexpr int kMaxBlocks = 128;
  static constexpr int kMaxOnsets = 8;

  std::uint64_t firstBlock = 0; ///< block index of stemsDb[0] / refDb[0]
  int numBlocks = 0;
  int numOnsets = 0;
  float blockSeconds = 0.001f;
  bool refPresent = true;
  bool side = false; ///< the side is analysed
  float stemsDb[kMaxBlocks] {};
  float refDb[kMaxBlocks] {};
  analysis::OnsetEvent onsets[kMaxOnsets] {};
};

namespace detail
{
inline bool readChunk(int msgTag, int dataSize, const void* pData, TransientChunk& out)
{
  if (msgTag != kMsgTagTransientChunk || dataSize != static_cast<int>(sizeof(TransientChunk)) || pData == nullptr)
    return false;
  std::memcpy(&out, pData, sizeof(TransientChunk));
  return true;
}

/** Recent onsets, newest last. */
template <std::size_t N>
struct OnsetRing
{
  std::array<analysis::OnsetEvent, N> items {};
  std::size_t count = 0, next = 0;

  void push(const analysis::OnsetEvent& e)
  {
    items[next] = e;
    next = (next + 1) % N;
    count = std::min(count + 1, N);
  }

  template <typename F>
  void forEach(F&& f) const
  {
    for (std::size_t k = 0; k < count; k++)
      f(items[(next + N - count + k) % N]);
  }
};

/** "-1.0 s" / "+25 ms" style offset labels. */
inline const char* offsetLabel(double seconds, char* buf, std::size_t size)
{
  if (std::fabs(seconds) < 1.0)
    std::snprintf(buf, size, "%+.0f ms", seconds * 1000.0);
  else
    std::snprintf(buf, size, "%+.1f s", seconds);
  return buf;
}
} // namespace detail

// ---------------------------------------------------------------------------------------------

class TransientControl : public IControl, public ICaptureView
{
public:
  static constexpr int kBlocks = 2000; ///< live window: about 2 s at 1 ms per block
  static constexpr float kTopDb = 0.f;
  static constexpr float kBottomDb = -60.f;

  /** `onZoom(+1)` widens the capture window, `onZoom(-1)` narrows it; `onSeek(sample)` moves the cursor. */
  TransientControl(const IRECT& bounds, std::function<void(int)> onZoom, std::function<void(long long)> onSeek)
  : IControl(bounds)
  , mOnZoom(std::move(onZoom))
  , mOnSeek(std::move(onSeek))
  {
    mStems.fill(analysis::TransientAnalyzer::kFloorDb);
    mRef.fill(analysis::TransientAnalyzer::kFloorDb);
  }

  void ClearLive() override
  {
    // The analyzer restarts its block count, so the old blocks can't be kept.
    mStems.fill(analysis::TransientAnalyzer::kFloorDb);
    mRef.fill(analysis::TransientAnalyzer::kFloorDb);
    mLatest = 0;
    mHaveBlocks = false;
    mOnsets = {};
    if (!mCapture)
      SetDirty(false);
  }

  void OnMsgFromDelegate(int msgTag, int dataSize, const void* pData) override
  {
    TransientChunk c;
    if (!detail::readChunk(msgTag, dataSize, pData, c))
      return;

    // Keep recording live data while a capture is shown, so returning to live shows recent history.
    mRefPresent = c.refPresent;
    mSide = c.side;
    mBlockSeconds = c.blockSeconds;
    for (int i = 0; i < c.numBlocks; i++)
    {
      const std::uint64_t index = c.firstBlock + static_cast<std::uint64_t>(i);
      mStems[index % kBlocks] = c.stemsDb[i];
      mRef[index % kBlocks] = c.refDb[i];
      mLatest = index;
      mHaveBlocks = true;
    }
    for (int i = 0; i < c.numOnsets; i++)
      mOnsets.push(c.onsets[i]);
    if (!mCapture)
      SetDirty(false);
  }

  void SetCaptureView(const CaptureViewState* state) override
  {
    if (state != nullptr && state->capture != nullptr)
      mCaptureState = *state;
    else
      mCaptureState = CaptureViewState {};
    mCapture = mCaptureState.capture.get();
    SetDirty(false);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    if (!mCapture)
      return;
    if (mZoomOutRect.Contains(x, y))
      mOnZoom(+1);
    else if (mZoomInRect.Contains(x, y))
      mOnZoom(-1);
    else if (mPlot.Contains(x, y) && mWindowBlocks > 0)
    {
      const double block = static_cast<double>(mFirstBlock) + (x - mPlot.L) / mPlot.W() * static_cast<double>(mWindowBlocks);
      mOnSeek(static_cast<long long>(block * static_cast<double>(mCapture->blockSize())));
    }
  }

  void OnMouseWheel(float x, float y, const IMouseMod& mod, float d) override
  {
    if (mCapture && d != 0.f)
      mOnZoom(d > 0.f ? -1 : +1); // wheel up zooms in
  }

  void Draw(IGraphics& g) override
  {
    g.FillRect(toIColor(palette::background), mRECT);
    const IRECT info = mRECT.GetFromTop(18.f).GetReducedFromLeft(34.f).GetReducedFromRight(4.f);
    const IRECT markers = mRECT.GetFromTop(40.f).GetReducedFromTop(18.f).GetReducedFromLeft(34.f).GetReducedFromRight(4.f);
    mPlot = mRECT.GetReducedFromTop(42.f).GetReducedFromLeft(34.f).GetReducedFromBottom(18.f).GetReducedFromRight(4.f);

    // The window: which blocks are shown, and where they come from.
    double blockSeconds = mBlockSeconds;
    if (mCapture)
    {
      blockSeconds = static_cast<double>(mCapture->blockSize()) / mCapture->sampleRate();
      mWindowBlocks = std::max<long long>(2, std::llround(mCaptureState.ZoomSeconds() / blockSeconds));
      mFirstBlock = mCaptureState.cursor / static_cast<long long>(mCapture->blockSize()) - mWindowBlocks / 2;
    }
    else
    {
      mWindowBlocks = kBlocks;
      mFirstBlock = static_cast<long long>(mLatest) - kBlocks + 1;
    }
    DrawGrid(g, mPlot, mWindowBlocks * blockSeconds);
    DrawInfo(g, info);
    if (!mCapture && !mHaveBlocks)
      return;

    // One point per pixel column (or per block when zoomed in further): the maximum over its blocks.
    const long long n = mWindowBlocks;
    const int points = static_cast<int>(std::min<long long>(n, std::max(2, static_cast<int>(mPlot.W()))));
    mColStems.assign(static_cast<std::size_t>(points), analysis::TransientAnalyzer::kFloorDb);
    mColRef.assign(static_cast<std::size_t>(points), analysis::TransientAnalyzer::kFloorDb);
    float refPeak = analysis::TransientAnalyzer::kFloorDb, stemsPeak = refPeak;
    for (int c = 0; c < points; c++)
    {
      const long long b0 = c * n / points, b1 = std::max(b0 + 1, (c + 1) * n / points);
      for (long long b = b0; b < b1; b++)
      {
        float s, r;
        if (!BlockAt(mFirstBlock + b, s, r))
          continue;
        mColStems[static_cast<std::size_t>(c)] = std::max(mColStems[static_cast<std::size_t>(c)], s);
        mColRef[static_cast<std::size_t>(c)] = std::max(mColRef[static_cast<std::size_t>(c)], r);
      }
      refPeak = std::max(refPeak, mColRef[static_cast<std::size_t>(c)]);
      stemsPeak = std::max(stemsPeak, mColStems[static_cast<std::size_t>(c)]);
    }

    const bool refPresent = mCapture ? CaptureRefPresent() : mRefPresent;
    const bool side = mCapture ? mCapture->part() == analysis::StereoPart::Side : mSide;
    const char* notice = detail::referenceNotice(refPresent, refPeak, stemsPeak, side);
    const auto x = [&](std::size_t i) { return mPlot.L + mPlot.W() * static_cast<float>(i) / static_cast<float>(points - 1); };
    const auto y = [&](float db) { return mPlot.T + mPlot.H() * (kTopDb - std::clamp(db, kBottomDb, kTopDb)) / (kTopDb - kBottomDb); };
    const auto stems = [&](std::size_t i) { return mColStems[i]; };
    const auto ref = [&](std::size_t i) { return mColRef[i]; };
    const auto count = static_cast<std::size_t>(points);

    g.PathClipRegion(mPlot);
    if (!notice)
    {
      detail::fillUnder(g, count, mPlot.B, x, ref, y, palette::referenceFill);
      detail::fillDeltaBand(g, count, x, stems, ref, y);
    }
    detail::strokeCurve(g, count, x, stems, y, palette::stemsLine, 1.5f);
    g.PathClipRegion();

    if (!notice)
      DrawOnsets(g, markers);
    if (mCapture)
    {
      const float xc = BlockX(static_cast<double>(mCaptureState.cursor) / static_cast<double>(mCapture->blockSize()));
      g.DrawLine(COLOR_WHITE, xc, mPlot.T, xc, mPlot.B, nullptr, 1.f);
    }
    detail::drawNotice(g, mPlot, notice);
  }

private:
  bool BlockAt(long long index, float& stemsDb, float& refDb) const
  {
    if (mCapture)
    {
      const auto& blocks = mCapture->blocks();
      if (index < 0 || index >= static_cast<long long>(blocks.size()))
        return false;
      stemsDb = blocks[static_cast<std::size_t>(index)].stemsDb;
      refDb = blocks[static_cast<std::size_t>(index)].refDb;
      return true;
    }
    if (index < 0 || index > static_cast<long long>(mLatest) || index <= static_cast<long long>(mLatest) - kBlocks)
      return false;
    stemsDb = mStems[static_cast<std::size_t>(index) % kBlocks];
    refDb = mRef[static_cast<std::size_t>(index) % kBlocks];
    return true;
  }

  bool CaptureRefPresent() const
  {
    const auto& packets = mCapture->snapshot().packets;
    if (packets.empty())
      return true;
    const auto p = std::clamp<long long>(mCaptureState.cursor / static_cast<long long>(analysis::kCapturePacketSize), 0,
                                         static_cast<long long>(packets.size()) - 1);
    return packets[static_cast<std::size_t>(p)].refPresent;
  }

  float BlockX(double block) const
  {
    return mPlot.L + mPlot.W() * static_cast<float>((block - static_cast<double>(mFirstBlock)) / static_cast<double>(mWindowBlocks));
  }

  void DrawGrid(IGraphics& g, const IRECT& plot, double spanSeconds)
  {
    const IColor gridColor = toIColor(palette::grid);
    const IText dbText = detail::labelText(EAlign::Far, EVAlign::Middle);
    char buf[24];
    for (float db = kTopDb; db >= kBottomDb; db -= 12.f)
    {
      const float yp = plot.T + plot.H() * (kTopDb - db) / (kTopDb - kBottomDb);
      g.DrawLine(gridColor, plot.L, yp, plot.R, yp);
      std::snprintf(buf, sizeof(buf), "%.0f", db);
      g.DrawText(dbText, buf, IRECT(mRECT.L, yp - 7.f, plot.L - 5.f, yp + 7.f));
    }

    for (int s = 0; s <= 4; s++)
    {
      const float xp = plot.L + plot.W() * static_cast<float>(s) / 4.f;
      g.DrawLine(gridColor, xp, plot.T, xp, plot.B);
      // Live: time before now. Capture: time relative to the cursor (the centre).
      const double t = mCapture ? spanSeconds * (s - 2) / 4.0 : -spanSeconds * (4 - s) / 4.0;
      if (!mCapture && s == 4)
        std::snprintf(buf, sizeof(buf), "now");
      else if (mCapture && s == 2)
        std::snprintf(buf, sizeof(buf), "cursor");
      else
        detail::offsetLabel(t, buf, sizeof(buf));
      const EAlign align = s == 4 ? EAlign::Far : s == 0 ? EAlign::Near : EAlign::Center;
      const float shift = s == 4 ? -30.f : s == 0 ? 30.f : 0.f;
      g.DrawText(detail::labelText(align, EVAlign::Top), buf, IRECT(xp - 30.f, plot.B + 3.f, xp + 30.f, mRECT.B).GetHShifted(shift));
    }
  }

  /** Top line: the legend live; the selected hit's numbers and the zoom buttons in a capture. */
  void DrawInfo(IGraphics& g, const IRECT& area)
  {
    const IText text = detail::labelText(EAlign::Near, EVAlign::Middle);
    if (!mCapture)
    {
      // What the markers mean is in docs/manual.md, not on screen.
      mZoomInRect = mZoomOutRect = IRECT();
      using Item = detail::LegendItem;
      detail::drawLegend(g, area,
                         {Item{Item::Kind::Fill, palette::referenceFill, detail::kLegendReference, palette::referenceLine},
                          Item{Item::Kind::Line, palette::stemsLine, detail::kLegendStems}});
      return;
    }

    // Zoom: [-] 2 s [+] at the right.
    mZoomInRect = area.GetFromRight(20.f).GetCentredInside(18.f, 16.f);
    mZoomOutRect = area.GetFromRight(96.f).GetFromLeft(20.f).GetCentredInside(18.f, 16.f);
    const IColor button = toIColor(palette::historyNeutral);
    g.FillRoundRect(button, mZoomOutRect, 3.f);
    g.FillRoundRect(button, mZoomInRect, 3.f);
    const IText centred = detail::labelText(EAlign::Center, EVAlign::Middle);
    g.DrawText(centred, "-", mZoomOutRect);
    g.DrawText(centred, "+", mZoomInRect);
    char zoom[24];
    detail::offsetLabel(mCaptureState.ZoomSeconds(), zoom, sizeof(zoom));
    g.DrawText(centred, zoom + 1, IRECT(mZoomOutRect.R, area.T, mZoomInRect.L, area.B)); // drop the sign

    char buf[160];
    const int sel = mCaptureState.selectedOnset;
    if (sel >= 0 && sel < static_cast<int>(mCapture->onsets().size()))
    {
      const auto& e = mCapture->onsets()[static_cast<std::size_t>(sel)];
      char when[40];
      FormatCaptureTime(*mCapture, mCapture->onsetSample(static_cast<std::size_t>(sel)), when, sizeof(when));
      const double attackMs = static_cast<double>(e.peakBlock - e.block) * static_cast<double>(mCapture->blockSize()) / mCapture->sampleRate() * 1000.0;
      std::snprintf(buf, sizeof(buf), "Hit %d of %zu at %s     attack %+.1f dB (%s)     rise %.0f ms     pre-echo %+.1f dB     ref peak %.1f dBFS",
                    sel + 1, mCapture->onsets().size(), when, e.attackDeltaDb,
                    e.attackDeltaDb < -0.5f ? "softer" : e.attackDeltaDb > 0.5f ? "sharper" : "matched", attackMs, e.preEchoDb, e.refPeakDb);
      IText t = text;
      t.mSize = 13.f;
      t.mFGColor = COLOR_WHITE;
      g.DrawText(t, buf, area.GetReducedFromRight(100.f));
    }
    else
    {
      std::snprintf(buf, sizeof(buf), "%zu hits in this capture. Step with the hit buttons below, or click the view to move the cursor.",
                    mCapture->onsets().size());
      g.DrawText(text, buf, area.GetReducedFromRight(100.f));
    }
  }

  /** A hit: a marker and a line at its onset (where its attack starts). The selected hit also gets a
      faint dashed line at its peak, so its rise is visible. */
  void DrawOnset(IGraphics& g, const IRECT& markers, const analysis::OnsetEvent& e, bool selected)
  {
    const float attackDeltaDb = e.attackDeltaDb;
    const auto age = static_cast<long long>(e.block) - mFirstBlock;
    if (age < 0 || age >= mWindowBlocks)
      return;
    const float xp = BlockX(static_cast<double>(e.block));
    // Faint where the stems hardly have this hit (another instrument's, when the main input is part of the mix).
    const float opacity = selected ? 1.f : hitOpacity(e.stemsHit);
    IColor c = toIColor(onsetColor(attackDeltaDb));
    c.A = static_cast<int>(c.A * opacity);
    IColor line = selected ? COLOR_WHITE : c;
    line.A = selected ? 160 : static_cast<int>(70 * opacity);
    g.DrawLine(line, xp, mPlot.T, xp, mPlot.B);
    if (selected && e.peakBlock > e.block)
    {
      const float xpk = BlockX(static_cast<double>(e.peakBlock));
      g.DrawDottedLine(IColor(110, 255, 255, 255), xpk, mPlot.T, xpk, mPlot.B, nullptr, 1.f, 3.f);
    }
    const float w = selected ? 6.f : 4.f;
    g.FillTriangle(c, xp - w, markers.B - 2.f * w, xp + w, markers.B - 2.f * w, xp, markers.B - 1.f);
    if (selected)
      g.DrawTriangle(COLOR_WHITE, xp - w, markers.B - 2.f * w, xp + w, markers.B - 2.f * w, xp, markers.B - 1.f);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%+.1f", attackDeltaDb);
    IText t = detail::labelText(EAlign::Center, EVAlign::Bottom);
    t.mFGColor = c;
    g.DrawText(t, buf, IRECT(xp - 24.f, markers.T - 2.f, xp + 24.f, markers.B - 2.f * w - 1.f));
  }

  void DrawOnsets(IGraphics& g, const IRECT& markers)
  {
    if (mCapture)
    {
      const auto& onsets = mCapture->onsets();
      for (std::size_t i = 0; i < onsets.size(); i++)
        DrawOnset(g, markers, onsets[i], static_cast<int>(i) == mCaptureState.selectedOnset);
    }
    else
    {
      mOnsets.forEach([&](const analysis::OnsetEvent& e) { DrawOnset(g, markers, e, false); });
    }
  }

  std::function<void(int)> mOnZoom;
  std::function<void(long long)> mOnSeek;

  // Live data.
  std::array<float, kBlocks> mStems {}, mRef {};
  std::uint64_t mLatest = 0;
  bool mHaveBlocks = false;
  bool mRefPresent = true;
  bool mSide = false;
  float mBlockSeconds = 0.001f;
  detail::OnsetRing<64> mOnsets;

  // Capture.
  CaptureViewState mCaptureState;
  const analysis::CaptureAnalysis* mCapture = nullptr; // mCaptureState.capture.get(), or nullptr when live

  // Geometry of the last draw, for mouse hit-testing.
  IRECT mPlot, mZoomInRect, mZoomOutRect;
  long long mFirstBlock = 0, mWindowBlocks = 0;

  std::vector<float> mColStems, mColRef; // per-draw scratch, kept to avoid reallocating
};

// ---------------------------------------------------------------------------------------------

class TransientHistoryControl : public IControl, public ICaptureView
{
public:
  static constexpr double kSeconds = 8.0;
  static constexpr float kPreEchoMarkDb = 6.f;

  explicit TransientHistoryControl(const IRECT& bounds)
  : IControl(bounds)
  {
    SetIgnoreMouse(true);
  }

  void OnMsgFromDelegate(int msgTag, int dataSize, const void* pData) override
  {
    TransientChunk c;
    if (!detail::readChunk(msgTag, dataSize, pData, c))
      return;
    mBlockSeconds = c.blockSeconds;
    if (c.numBlocks > 0)
      mLatest = c.firstBlock + static_cast<std::uint64_t>(c.numBlocks - 1);
    for (int i = 0; i < c.numOnsets; i++)
      mOnsets.push(c.onsets[i]);
    if (!mCaptureState.capture)
      SetDirty(false);
  }

  void ClearLive() override
  {
    mLatest = 0;
    mOnsets = {};
    if (!mCaptureState.capture)
      SetDirty(false);
  }

  void SetCaptureView(const CaptureViewState* state) override
  {
    if (state != nullptr && state->capture != nullptr)
      mCaptureState = *state;
    else
      mCaptureState = CaptureViewState {};
    SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    g.FillRect(toIColor(palette::background), mRECT);
    const IRECT legend = mRECT.GetFromRight(58.f).GetReducedFromBottom(18.f).GetReducedFromTop(4.f);
    const IRECT strip = mRECT.GetReducedFromLeft(34.f).GetReducedFromRight(62.f).GetReducedFromBottom(18.f).GetReducedFromTop(4.f);
    const float mid = strip.MH();
    const auto* capture = mCaptureState.capture.get();

    const IColor gridColor = toIColor(palette::grid);
    g.DrawLine(gridColor, strip.L, mid, strip.R, mid);
    const IText axis = detail::labelText(EAlign::Far, EVAlign::Middle);
    g.DrawText(axis, "+6", IRECT(mRECT.L, strip.T, strip.L - 5.f, strip.T + 14.f));
    g.DrawText(axis, "0", IRECT(mRECT.L, mid - 7.f, strip.L - 5.f, mid + 7.f));
    g.DrawText(axis, "-6", IRECT(mRECT.L, strip.B - 14.f, strip.L - 5.f, strip.B));
    char left[16], right[16];
    if (capture)
    {
      detail::offsetLabel(-kSeconds / 2.0, left, sizeof(left));
      detail::offsetLabel(kSeconds / 2.0, right, sizeof(right));
    }
    else
    {
      std::snprintf(left, sizeof(left), "-%.0f s", kSeconds);
      std::snprintf(right, sizeof(right), "now");
    }
    g.DrawText(detail::labelText(EAlign::Near, EVAlign::Top), left, IRECT(strip.L, strip.B + 3.f, strip.L + 60.f, mRECT.B));
    g.DrawText(detail::labelText(EAlign::Far, EVAlign::Top), right, IRECT(strip.R - 60.f, strip.B + 3.f, strip.R, mRECT.B));

    // x position of an onset `t` seconds after the right edge's time (negative = earlier).
    const auto drawOnset = [&](double fromRightSeconds, const analysis::OnsetEvent& e, bool selected) {
      if (fromRightSeconds > 0.0 || fromRightSeconds < -kSeconds)
        return;
      const float xp = strip.R + strip.W() * static_cast<float>(fromRightSeconds / kSeconds);
      const float t = std::clamp(e.attackDeltaDb / kOnsetRangeDb, -1.f, 1.f);
      const float h = std::max(2.f, std::fabs(t) * strip.H() * 0.5f);
      const float w = selected ? 2.5f : 1.5f;
      const IRECT bar = t >= 0.f ? IRECT(xp - w, mid - h, xp + w, mid) : IRECT(xp - w, mid, xp + w, mid + h);
      IColor colour = toIColor(onsetColor(e.attackDeltaDb));
      colour.A = static_cast<int>(colour.A * hitOpacity(e.stemsHit));
      g.FillRect(selected ? COLOR_WHITE : colour, bar);
      if (e.preEchoDb > kPreEchoMarkDb)
        g.FillCircle(toIColor(palette::historyResidual), xp, strip.T + 4.f, 2.5f);
    };

    if (capture)
    {
      const double fs = capture->sampleRate();
      const double rightEdge = static_cast<double>(mCaptureState.cursor) / fs + kSeconds / 2.0;
      for (std::size_t i = 0; i < capture->onsets().size(); i++)
        drawOnset(static_cast<double>(capture->onsetSample(i)) / fs - rightEdge, capture->onsets()[i],
                  static_cast<int>(i) == mCaptureState.selectedOnset);
      const float xc = strip.MW();
      g.DrawLine(COLOR_WHITE, xc, strip.T, xc, strip.B, nullptr, 1.f);
    }
    else
    {
      const double secondsPerBlock = mBlockSeconds > 0.f ? mBlockSeconds : 0.001;
      mOnsets.forEach([&](const analysis::OnsetEvent& e) {
        drawOnset(-static_cast<double>(mLatest - std::min(mLatest, e.block)) * secondsPerBlock, e, false);
      });
    }

    const IText text(11.f, toIColor(palette::gridLabel), "Roboto-Regular", EAlign::Near, EVAlign::Middle);
    g.DrawText(text, "sharper", legend.GetFromTop(14.f));
    g.DrawText(text, "softer", legend.GetFromBottom(14.f));
    g.FillCircle(toIColor(palette::historyResidual), legend.L + 4.f, legend.MH(), 2.5f);
    g.DrawText(text, "pre-echo", legend.GetCentredInside(legend.W(), 14.f).GetReducedFromLeft(10.f));
  }

private:
  std::uint64_t mLatest = 0;
  float mBlockSeconds = 0.001f;
  detail::OnsetRing<256> mOnsets;
  CaptureViewState mCaptureState;
};
} // namespace sane::ui

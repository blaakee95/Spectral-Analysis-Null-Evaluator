#pragma once

// Transient views, fed TransientChunks from SANE::OnIdle:
//   TransientControl         - scrolling envelopes over the last 2 s: reference as a gray fill, stems as
//                              a yellow line, the gap red (stems louder) or blue (softer), with onset
//                              markers labelled with their attack difference.
//   TransientHistoryControl  - onsets over the last 8 s as bars: up/red = sharper attack,
//                              down/blue = softer, with a dot where there's pre-echo.

#include "dsp/analysis/TransientAnalyzer.h"
#include "ui/SpectrumControls.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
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
} // namespace detail

// ---------------------------------------------------------------------------------------------

class TransientControl : public IControl
{
public:
  static constexpr int kBlocks = 2000; ///< about 2 s at 1 ms per block
  static constexpr float kTopDb = 0.f;
  static constexpr float kBottomDb = -60.f;

  explicit TransientControl(const IRECT& bounds)
  : IControl(bounds)
  {
    SetIgnoreMouse(true);
    mStems.fill(analysis::TransientAnalyzer::kFloorDb);
    mRef.fill(analysis::TransientAnalyzer::kFloorDb);
  }

  void OnMsgFromDelegate(int msgTag, int dataSize, const void* pData) override
  {
    TransientChunk c;
    if (!detail::readChunk(msgTag, dataSize, pData, c))
      return;

    mRefPresent = c.refPresent;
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
    SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    g.FillRect(toIColor(palette::background), mRECT);
    const IRECT markers = mRECT.GetFromTop(22.f).GetReducedFromLeft(34.f).GetReducedFromRight(4.f);
    const IRECT plot = mRECT.GetReducedFromTop(26.f).GetReducedFromLeft(34.f).GetReducedFromBottom(18.f).GetReducedFromRight(4.f);
    DrawGrid(g, plot);
    if (!mHaveBlocks)
      return;

    // One value per pixel column: the maximum over the blocks that column covers.
    const int cols = std::max(2, static_cast<int>(plot.W()));
    mColStems.assign(static_cast<std::size_t>(cols), analysis::TransientAnalyzer::kFloorDb);
    mColRef.assign(static_cast<std::size_t>(cols), analysis::TransientAnalyzer::kFloorDb);
    const std::int64_t oldest = static_cast<std::int64_t>(mLatest) - kBlocks + 1;
    float refPeak = analysis::TransientAnalyzer::kFloorDb, stemsPeak = refPeak;
    for (int c = 0; c < cols; c++)
    {
      const int b0 = c * kBlocks / cols, b1 = std::max(b0 + 1, (c + 1) * kBlocks / cols);
      for (int b = b0; b < b1; b++)
      {
        const std::int64_t index = oldest + b;
        if (index < 0)
          continue;
        const auto k = static_cast<std::size_t>(index % kBlocks);
        mColStems[static_cast<std::size_t>(c)] = std::max(mColStems[static_cast<std::size_t>(c)], mStems[k]);
        mColRef[static_cast<std::size_t>(c)] = std::max(mColRef[static_cast<std::size_t>(c)], mRef[k]);
      }
      refPeak = std::max(refPeak, mColRef[static_cast<std::size_t>(c)]);
      stemsPeak = std::max(stemsPeak, mColStems[static_cast<std::size_t>(c)]);
    }

    const char* notice = detail::referenceNotice(mRefPresent, refPeak, stemsPeak);
    const auto x = [&](std::size_t i) { return plot.L + plot.W() * static_cast<float>(i) / static_cast<float>(cols - 1); };
    const auto y = [&](float db) { return plot.T + plot.H() * (kTopDb - std::clamp(db, kBottomDb, kTopDb)) / (kTopDb - kBottomDb); };
    const auto stems = [&](std::size_t i) { return mColStems[i]; };
    const auto ref = [&](std::size_t i) { return mColRef[i]; };
    const auto n = static_cast<std::size_t>(cols);

    g.PathClipRegion(plot);
    if (!notice)
    {
      detail::fillUnder(g, n, plot.B, x, ref, y, palette::referenceFill);
      detail::fillDeltaBand(g, n, x, stems, ref, y);
    }
    detail::strokeCurve(g, n, x, stems, y, palette::stemsLine, 1.5f);
    g.PathClipRegion();

    if (!notice)
      DrawOnsets(g, plot, markers, oldest);
    detail::drawNotice(g, plot, notice);
  }

private:
  void DrawGrid(IGraphics& g, const IRECT& plot)
  {
    const IColor gridColor = toIColor(palette::grid);
    const IText dbText = detail::labelText(EAlign::Far, EVAlign::Middle);
    char buf[16];
    for (float db = kTopDb; db >= kBottomDb; db -= 12.f)
    {
      const float yp = plot.T + plot.H() * (kTopDb - db) / (kTopDb - kBottomDb);
      g.DrawLine(gridColor, plot.L, yp, plot.R, yp);
      std::snprintf(buf, sizeof(buf), "%.0f", db);
      g.DrawText(dbText, buf, IRECT(mRECT.L, yp - 7.f, plot.L - 5.f, yp + 7.f));
    }

    const double span = kBlocks * static_cast<double>(mBlockSeconds);
    for (int s = 0; s <= 4; s++)
    {
      const float xp = plot.L + plot.W() * static_cast<float>(s) / 4.f;
      g.DrawLine(gridColor, xp, plot.T, xp, plot.B);
      if (s == 4)
        std::snprintf(buf, sizeof(buf), "now");
      else
        std::snprintf(buf, sizeof(buf), "-%.1f s", span * (4 - s) / 4.0);
      g.DrawText(detail::labelText(s == 4 ? EAlign::Far : s == 0 ? EAlign::Near : EAlign::Center, EVAlign::Top), buf,
                 IRECT(xp - 30.f, plot.B + 3.f, xp + 30.f, mRECT.B).GetHShifted(s == 4 ? -30.f : s == 0 ? 30.f : 0.f));
    }
  }

  void DrawOnsets(IGraphics& g, const IRECT& plot, const IRECT& markers, std::int64_t oldest)
  {
    char buf[16];
    mOnsets.forEach([&](const analysis::OnsetEvent& e) {
      const auto age = static_cast<std::int64_t>(e.block) - oldest;
      if (age < 0 || age >= kBlocks)
        return;
      const float xp = plot.L + plot.W() * static_cast<float>(age) / static_cast<float>(kBlocks - 1);
      const IColor c = toIColor(onsetColor(e.attackDeltaDb));
      IColor line = c;
      line.A = 70;
      g.DrawLine(line, xp, plot.T, xp, plot.B);
      g.FillTriangle(c, xp - 4.f, markers.B - 8.f, xp + 4.f, markers.B - 8.f, xp, markers.B - 1.f);
      std::snprintf(buf, sizeof(buf), "%+.1f", e.attackDeltaDb);
      IText t = detail::labelText(EAlign::Center, EVAlign::Bottom);
      t.mFGColor = c;
      g.DrawText(t, buf, IRECT(xp - 24.f, markers.T, xp + 24.f, markers.B - 9.f));
    });
  }

  std::array<float, kBlocks> mStems {}, mRef {};
  std::uint64_t mLatest = 0;
  bool mHaveBlocks = false;
  bool mRefPresent = true;
  float mBlockSeconds = 0.001f;
  detail::OnsetRing<64> mOnsets;
  std::vector<float> mColStems, mColRef; // per-draw scratch, kept to avoid reallocating
};

// ---------------------------------------------------------------------------------------------

class TransientHistoryControl : public IControl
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
    SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    g.FillRect(toIColor(palette::background), mRECT);
    const IRECT legend = mRECT.GetFromRight(58.f).GetReducedFromBottom(18.f).GetReducedFromTop(4.f);
    const IRECT strip = mRECT.GetReducedFromLeft(34.f).GetReducedFromRight(62.f).GetReducedFromBottom(18.f).GetReducedFromTop(4.f);
    const float mid = strip.MH();

    const IColor gridColor = toIColor(palette::grid);
    g.DrawLine(gridColor, strip.L, mid, strip.R, mid);
    const IText axis = detail::labelText(EAlign::Far, EVAlign::Middle);
    g.DrawText(axis, "+6", IRECT(mRECT.L, strip.T, strip.L - 5.f, strip.T + 14.f));
    g.DrawText(axis, "0", IRECT(mRECT.L, mid - 7.f, strip.L - 5.f, mid + 7.f));
    g.DrawText(axis, "-6", IRECT(mRECT.L, strip.B - 14.f, strip.L - 5.f, strip.B));
    char buf[16];
    std::snprintf(buf, sizeof(buf), "-%.0f s", kSeconds);
    g.DrawText(detail::labelText(EAlign::Near, EVAlign::Top), buf, IRECT(strip.L, strip.B + 3.f, strip.L + 60.f, mRECT.B));
    g.DrawText(detail::labelText(EAlign::Far, EVAlign::Top), "now", IRECT(strip.R - 60.f, strip.B + 3.f, strip.R, mRECT.B));

    const double secondsPerBlock = mBlockSeconds > 0.f ? mBlockSeconds : 0.001;
    mOnsets.forEach([&](const analysis::OnsetEvent& e) {
      const double age = static_cast<double>(mLatest - std::min(mLatest, e.block)) * secondsPerBlock;
      if (age > kSeconds)
        return;
      const float xp = strip.R - strip.W() * static_cast<float>(age / kSeconds);
      const float t = std::clamp(e.attackDeltaDb / kOnsetRangeDb, -1.f, 1.f);
      const float h = std::max(2.f, std::fabs(t) * strip.H() * 0.5f);
      const IRECT bar = t >= 0.f ? IRECT(xp - 1.5f, mid - h, xp + 1.5f, mid) : IRECT(xp - 1.5f, mid, xp + 1.5f, mid + h);
      g.FillRect(toIColor(onsetColor(e.attackDeltaDb)), bar);
      if (e.preEchoDb > kPreEchoMarkDb)
        g.FillCircle(toIColor(palette::historyResidual), xp, strip.T + 4.f, 2.5f);
    });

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
};
} // namespace sane::ui

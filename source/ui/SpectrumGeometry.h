#pragma once

// Where the spectrum overlay draws things: display point <-> x, and level <-> y. Plain C++ (no
// iPlug2), so the mapping the hover readout relies on is unit-tested (tests/test_SpectrumGeometry.cpp).

#include "dsp/analysis/SpectrumAnalyzer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace sane::ui
{
/** x of display point `i` on a plot spanning [left, left + width]: points are evenly spaced, which
    is log-spaced in frequency because the points are. */
inline float spectrumPointX(std::size_t i, float left, float width)
{
  return left + width * static_cast<float>(i) / static_cast<float>(analysis::kSpectrumPoints - 1);
}

/** The display point drawn nearest to `x`, clamped to the plot. */
inline std::size_t spectrumPointAtX(float x, float left, float width)
{
  if (!(width > 0.f))
    return 0;
  const float t = std::clamp((x - left) / width, 0.f, 1.f);
  return static_cast<std::size_t>(std::lround(t * static_cast<float>(analysis::kSpectrumPoints - 1)));
}

/** y of a level on a plot spanning [top, top + height] from topDb (top edge) down to bottomDb, clamped. */
inline float spectrumLevelY(float db, float top, float height, float topDb, float bottomDb)
{
  return top + height * (topDb - std::clamp(db, bottomDb, topDb)) / (topDb - bottomDb);
}
} // namespace sane::ui

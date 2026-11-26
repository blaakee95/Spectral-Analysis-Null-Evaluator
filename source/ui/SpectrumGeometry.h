#pragma once

// Where the spectrum overlay draws things: display point <-> x, level <-> y, and the shapes of the
// red/blue band between the curves. Plain C++ (no iPlug2), so it is unit-tested
// (tests/test_SpectrumGeometry.cpp).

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

struct BandPoint
{
  float x, y;
};

/** The shapes of one colour of the band between a stems curve and a reference curve: `louder`
    selects the red side (stems above the reference) or the blue side (below). Calls
    emit(const BandPoint* points, int n) once per polygon (n = 3 or 4), one per segment between
    neighbouring points that has any of this colour; a segment whose delta changes sign gives a
    triangle up to the crossing. Gated points (analysis::levelDeltaDb == 0) have no band, so the
    stems curve is taken to meet the reference there.
    x(i): position of point i. stems(i), ref(i): levels in dB. y(dB): vertical position. */
template <typename X, typename S, typename R, typename Y, typename Emit>
void forEachBandPolygon(std::size_t count, X x, S stems, R ref, Y y, bool louder, Emit emit)
{
  for (std::size_t i = 0; i + 1 < count; i++)
  {
    const float r0 = ref(i), r1 = ref(i + 1);
    const float d0 = analysis::levelDeltaDb(stems(i), r0);
    const float d1 = analysis::levelDeltaDb(stems(i + 1), r1);
    const float s0 = d0 == 0.f ? r0 : stems(i);
    const float s1 = d1 == 0.f ? r1 : stems(i + 1);
    const float x0 = x(i), x1 = x(i + 1);

    const bool in0 = louder ? d0 > 0.f : d0 < 0.f;
    const bool in1 = louder ? d1 > 0.f : d1 < 0.f;
    if (!in0 && !in1)
      continue;

    if (in0 && in1)
    {
      const BandPoint quad[4] = {{x0, y(r0)}, {x0, y(s0)}, {x1, y(s1)}, {x1, y(r1)}};
      emit(quad, 4);
      continue;
    }
    // Crossing at t along the segment, where the delta passes through zero.
    const float t = d0 / (d0 - d1);
    const BandPoint c {x0 + (x1 - x0) * t, y(r0 + (r1 - r0) * t)};
    if (in0)
    {
      const BandPoint tri[3] = {{x0, y(r0)}, {x0, y(s0)}, c};
      emit(tri, 3);
    }
    else
    {
      const BandPoint tri[3] = {c, {x1, y(s1)}, {x1, y(r1)}};
      emit(tri, 3);
    }
  }
}
} // namespace sane::ui

#pragma once

// Colours for SANE's spectrum views. Plain C++ (no IGraphics) so it can be unit-tested;
// the controls convert Rgba to IColor.

#include "dsp/analysis/SpectrumAnalyzer.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sane::ui
{
struct Rgba
{
    std::uint8_t r = 0, g = 0, b = 0, a = 255;
    bool operator== (const Rgba&) const = default;
};

namespace palette
{
inline constexpr Rgba background { 18, 18, 21, 255 };
inline constexpr Rgba grid { 255, 255, 255, 28 };
inline constexpr Rgba gridLabel { 170, 170, 178, 255 };
inline constexpr Rgba referenceFill { 150, 150, 158, 90 };
inline constexpr Rgba referenceLine { 175, 175, 182, 160 };
inline constexpr Rgba stemsLine { 255, 210, 60, 255 };
inline constexpr Rgba bandLouder { 235, 72, 60, 175 };  ///< stems louder than the reference
inline constexpr Rgba bandQuieter { 70, 135, 255, 175 }; ///< stems quieter than the reference
inline constexpr Rgba residualFill { 255, 145, 40, 150 };

/** History strip: colour of a matching cell, and the hues the delta moves towards. */
inline constexpr Rgba historyNeutral { 48, 48, 54, 255 };
inline constexpr Rgba historyLouder { 255, 70, 55, 255 };
inline constexpr Rgba historyQuieter { 60, 130, 255, 255 };
inline constexpr Rgba historyResidual { 255, 150, 40, 255 };
} // namespace palette

/** Level delta (dB) at which the history strip reaches full red or blue. */
inline constexpr float kDeltaRangeDb = 12.0f;

/** Null depth (dB relative to the reference) shown as neutral in residual mode; 0 dB is full orange. */
inline constexpr float kResidualRangeDb = 48.0f;

/** Signal level range (dBFS above the delta gate) over which history cells fade in from the background. */
inline constexpr float kFadeRangeDb = 30.0f;

namespace detail
{
inline Rgba mix (Rgba from, Rgba to, float t) noexcept
{
    t = std::clamp (t, 0.0f, 1.0f);
    const auto ch = [t] (std::uint8_t a, std::uint8_t b) {
        return static_cast<std::uint8_t> (std::lround (a + (static_cast<float> (b) - a) * t));
    };
    return { ch (from.r, to.r), ch (from.g, to.g), ch (from.b, to.b), ch (from.a, to.a) };
}

/** 0 at the delta gate, 1 once the louder signal is kFadeRangeDb above it. */
inline float levelVisibility (float levelDb) noexcept
{
    return std::clamp ((levelDb - analysis::kDeltaGateDb) / kFadeRangeDb, 0.0f, 1.0f);
}
} // namespace detail

/** History-strip colour for a level delta (stems - reference, dB). Blue when the stems are quieter,
    red when louder, neutral when matched. The square-root curve keeps a 1 dB error visible.
    `levelDb` is the louder of the two signals: quiet cells fade into the background. */
inline Rgba deltaColor (float deltaDb, float levelDb) noexcept
{
    const float t = std::clamp (deltaDb / kDeltaRangeDb, -1.0f, 1.0f);
    const Rgba hue = t < 0.0f ? palette::historyQuieter : palette::historyLouder;
    const Rgba cell = detail::mix (palette::historyNeutral, hue, std::sqrt (std::abs (t)));
    return detail::mix (palette::background, cell, detail::levelVisibility (levelDb));
}

/** History-strip colour for null depth (residual relative to the reference, dB): neutral for a
    null deeper than kResidualRangeDb, full orange when the residual is as loud as the reference. */
inline Rgba residualColor (float residualRelDb, float levelDb) noexcept
{
    const float t = std::clamp ((residualRelDb + kResidualRangeDb) / kResidualRangeDb, 0.0f, 1.0f);
    const Rgba cell = detail::mix (palette::historyNeutral, palette::historyResidual, t);
    return detail::mix (palette::background, cell, detail::levelVisibility (levelDb));
}
} // namespace sane::ui

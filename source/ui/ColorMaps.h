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
inline constexpr Rgba historyPhase { 175, 95, 255, 255 }; ///< phase deviation (violet)
} // namespace palette

/** Level delta (dB) at which the history strip reaches full red or blue. */
inline constexpr float kDeltaRangeDb = 12.0f;

/** Null depth (dB relative to the reference) shown as neutral in residual mode; 0 dB is full orange. */
inline constexpr float kResidualRangeDb = 48.0f;

/** Phase deviation (degrees) at which the history strip reaches full violet. */
inline constexpr float kPhaseRangeDeg = 90.0f;

/** Attack difference (dB) at which onset markers reach full red or blue. */
inline constexpr float kOnsetRangeDb = 6.0f;

/** Signal level range (dBFS above the delta gate) over which history cells fade in from the background. */
inline constexpr float kFadeRangeDb = 30.0f;

/** Stem fit is shown where the stems' level relative to the mix is at least kFitShownShareDb, fading in
    until kFitFullShareDb: below that the stems are too small a part of the mix for their fit to mean much. */
inline constexpr float kFitShownShareDb = -30.0f;
inline constexpr float kFitFullShareDb = -15.0f;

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

/** History-strip colour for a phase deviation (degrees, 0..180): neutral when in phase, full violet
    from kPhaseRangeDeg. Cells fade into the background as coherence drops (the phase there means
    little) and as the signal gets quiet. */
inline Rgba phaseColor (float deviationDeg, float coherence, float levelDb) noexcept
{
    const float t = std::clamp (deviationDeg / kPhaseRangeDeg, 0.0f, 1.0f);
    const Rgba cell = detail::mix (palette::historyNeutral, palette::historyPhase, std::sqrt (t));
    return detail::mix (palette::background, cell, std::clamp (coherence, 0.0f, 1.0f) * detail::levelVisibility (levelDb));
}

/** Stem fit: 0 where the stems' level relative to the mix (dB) is below kFitShownShareDb, 1 from kFitFullShareDb. */
inline float fitVisibility (float shareDb) noexcept
{
    return std::clamp ((shareDb - kFitShownShareDb) / (kFitFullShareDb - kFitShownShareDb), 0.0f, 1.0f);
}

/** History-strip colour for the stem fit (dB), as deltaColor: blue where part of the stems' content is
    in other stems (negative), red where they have content the mix lacks (positive). Faded where the
    stems are a small part of the mix (fitVisibility, from `shareDb` = stems - reference) and where the
    signal is quiet. */
inline Rgba fitColor (float fitDb, float shareDb, float levelDb) noexcept
{
    const float t = std::clamp (fitDb / kDeltaRangeDb, -1.0f, 1.0f);
    const Rgba cell = detail::mix (palette::historyNeutral, t < 0.0f ? palette::historyQuieter : palette::historyLouder, std::sqrt (std::abs (t)));
    return detail::mix (palette::background, cell, fitVisibility (shareDb) * detail::levelVisibility (levelDb));
}

/** A hit is drawn faint where the stems hardly have it (OnsetEvent::stemsHit, the stems' spectral rise
    against the reference's), as when the main input is one stem and the hit is another instrument's:
    fully faint at kHitFadedBelow or less, full from kHitShownFrom. A full stem sum reads about 1. */
inline constexpr float kHitFadedBelow = 0.25f;
inline constexpr float kHitShownFrom = 0.6f;
inline constexpr float kHitFadedOpacity = 0.2f;

/** Opacity (kHitFadedOpacity..1) of a hit's marker for its OnsetEvent::stemsHit. */
inline float hitOpacity (float stemsHit) noexcept
{
    const float t = std::clamp ((stemsHit - kHitFadedBelow) / (kHitShownFrom - kHitFadedBelow), 0.0f, 1.0f);
    return kHitFadedOpacity + (1.0f - kHitFadedOpacity) * t;
}

/** Colour of an onset marker for its attack difference (dB): blue when the stems' attack is softer,
    red when sharper, neutral when matched, saturating at kOnsetRangeDb. */
inline Rgba onsetColor (float attackDeltaDb) noexcept
{
    const float t = std::clamp (attackDeltaDb / kOnsetRangeDb, -1.0f, 1.0f);
    return detail::mix (palette::historyNeutral, t < 0.0f ? palette::historyQuieter : palette::historyLouder, std::sqrt (std::abs (t)));
}
} // namespace sane::ui

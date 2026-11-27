#include "ui/ColorMaps.h"

#include <catch2/catch_test_macros.hpp>

using namespace sane;
using ui::Rgba;

namespace
{
constexpr float kLoud = -10.0f; // well above the fade range
}

TEST_CASE ("A matched cell is neutral", "[colors]")
{
    CHECK (ui::deltaColor (0.0f, kLoud) == ui::palette::historyNeutral);
}

TEST_CASE ("The sign of the delta picks the hue", "[colors]")
{
    const Rgba quieter = ui::deltaColor (-3.0f, kLoud);
    const Rgba louder = ui::deltaColor (3.0f, kLoud);
    CHECK (quieter.b > quieter.r);
    CHECK (louder.r > louder.b);

    // Even 1 dB is clearly visible.
    const Rgba slight = ui::deltaColor (1.0f, kLoud);
    CHECK (slight.r - ui::palette::historyNeutral.r > 40);
}

TEST_CASE ("Deltas beyond the range clamp to the full hue", "[colors]")
{
    CHECK (ui::deltaColor (12.0f, kLoud) == ui::palette::historyLouder);
    CHECK (ui::deltaColor (40.0f, kLoud) == ui::palette::historyLouder);
    CHECK (ui::deltaColor (-12.0f, kLoud) == ui::palette::historyQuieter);
    CHECK (ui::deltaColor (-40.0f, kLoud) == ui::palette::historyQuieter);
}

TEST_CASE ("Quiet cells fade into the background", "[colors]")
{
    CHECK (ui::deltaColor (-12.0f, analysis::kDeltaGateDb) == ui::palette::background);
    CHECK (ui::deltaColor (6.0f, -200.0f) == ui::palette::background);
    CHECK (ui::residualColor (0.0f, -200.0f) == ui::palette::background);
}

TEST_CASE ("Residual colour runs from neutral (deep null) to orange (no null)", "[colors]")
{
    CHECK (ui::residualColor (-60.0f, kLoud) == ui::palette::historyNeutral);
    CHECK (ui::residualColor (0.0f, kLoud) == ui::palette::historyResidual);
    CHECK (ui::residualColor (6.0f, kLoud) == ui::palette::historyResidual);
    CHECK (ui::residualColor (-12.0f, kLoud).r > ui::residualColor (-36.0f, kLoud).r);
}

TEST_CASE ("Phase colour: neutral in phase, violet out of phase, faded without coherence", "[colors]")
{
    CHECK (ui::phaseColor (0.0f, 1.0f, kLoud) == ui::palette::historyNeutral);
    CHECK (ui::phaseColor (90.0f, 1.0f, kLoud) == ui::palette::historyPhase);
    CHECK (ui::phaseColor (180.0f, 1.0f, kLoud) == ui::palette::historyPhase);
    CHECK (ui::phaseColor (90.0f, 0.0f, kLoud) == ui::palette::background);
    CHECK (ui::phaseColor (90.0f, 1.0f, -200.0f) == ui::palette::background);
    CHECK (ui::phaseColor (45.0f, 1.0f, kLoud).b > ui::phaseColor (10.0f, 1.0f, kLoud).b);
}

TEST_CASE ("Onset colour follows the attack difference", "[colors]")
{
    CHECK (ui::onsetColor (0.0f) == ui::palette::historyNeutral);
    CHECK (ui::onsetColor (-6.0f) == ui::palette::historyQuieter);
    CHECK (ui::onsetColor (-20.0f) == ui::palette::historyQuieter);
    CHECK (ui::onsetColor (6.0f) == ui::palette::historyLouder);
    const Rgba softer = ui::onsetColor (-2.0f);
    CHECK (softer.b > softer.r);
}

TEST_CASE ("Fit colour uses the delta hues and fades where the stems are a small part", "[colors][fit]")
{
    const float strong = ui::kFitFullShareDb + 1.0f;
    CHECK (ui::fitColor (0.0f, strong, kLoud) == ui::palette::historyNeutral);
    CHECK (ui::fitColor (-ui::kDeltaRangeDb, strong, kLoud) == ui::palette::historyQuieter); // part of it is elsewhere
    CHECK (ui::fitColor (ui::kDeltaRangeDb, strong, kLoud) == ui::palette::historyLouder);   // content the mix lacks
    CHECK (ui::fitColor (-12.0f, ui::kFitShownShareDb - 1.0f, kLoud) == ui::palette::background);
    CHECK (ui::fitVisibility (ui::kFitShownShareDb) == 0.0f);
    CHECK (ui::fitVisibility (ui::kFitFullShareDb) == 1.0f);
    CHECK (ui::fitVisibility (-20.0f) > 0.0f);
    CHECK (ui::fitVisibility (-20.0f) < 1.0f);
}

TEST_CASE ("Hits the stems hardly have are drawn faint", "[colors][transients]")
{
    CHECK (ui::hitOpacity (1.0f) == 1.0f);   // a full stem sum
    CHECK (ui::hitOpacity (3.0f) == 1.0f);   // a stem that carries the hit
    CHECK (ui::hitOpacity (ui::kHitShownFrom) == 1.0f);
    CHECK (ui::hitOpacity (0.0f) == ui::kHitFadedOpacity); // another instrument's hit
    CHECK (ui::hitOpacity (ui::kHitFadedBelow) == ui::kHitFadedOpacity);
    CHECK (ui::hitOpacity (0.4f) > ui::kHitFadedOpacity);
    CHECK (ui::hitOpacity (0.4f) < 1.0f);
}

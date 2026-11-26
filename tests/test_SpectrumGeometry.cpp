#include "ui/SpectrumGeometry.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace sane;
using analysis::kSpectrumPoints;

TEST_CASE ("Geometry: points span the plot, first at the left edge and last at the right", "[ui][geometry]")
{
    CHECK (ui::spectrumPointX (0, 34.f, 800.f) == 34.f);
    CHECK (ui::spectrumPointX (kSpectrumPoints - 1, 34.f, 800.f) == Catch::Approx (834.f));
    for (std::size_t i = 1; i < kSpectrumPoints; ++i)
        CHECK (ui::spectrumPointX (i, 34.f, 800.f) > ui::spectrumPointX (i - 1, 34.f, 800.f));
}

TEST_CASE ("Geometry: the hover readout picks the point drawn under the mouse", "[ui][geometry]")
{
    // Every point's own x maps back to that point, at any plot width (including ones narrower than 256 px).
    for (float width : { 120.f, 255.f, 800.f, 1733.f })
        for (std::size_t i = 0; i < kSpectrumPoints; ++i)
        {
            INFO ("width " << width << ", point " << i);
            CHECK (ui::spectrumPointAtX (ui::spectrumPointX (i, 10.f, width), 10.f, width) == i);
        }

    // Between two points, the nearer one wins.
    const float a = ui::spectrumPointX (100, 0.f, 800.f), b = ui::spectrumPointX (101, 0.f, 800.f);
    CHECK (ui::spectrumPointAtX (a + 0.4f * (b - a), 0.f, 800.f) == 100);
    CHECK (ui::spectrumPointAtX (a + 0.6f * (b - a), 0.f, 800.f) == 101);

    // Outside the plot: clamped to the end points.
    CHECK (ui::spectrumPointAtX (-50.f, 0.f, 800.f) == 0);
    CHECK (ui::spectrumPointAtX (900.f, 0.f, 800.f) == kSpectrumPoints - 1);
    CHECK (ui::spectrumPointAtX (5.f, 0.f, 0.f) == 0); // degenerate plot
}

TEST_CASE ("Geometry: levels map linearly from the top dB to the bottom dB, clamped", "[ui][geometry]")
{
    CHECK (ui::spectrumLevelY (6.f, 100.f, 204.f, 6.f, -96.f) == 100.f);
    CHECK (ui::spectrumLevelY (-96.f, 100.f, 204.f, 6.f, -96.f) == Catch::Approx (304.f));
    CHECK (ui::spectrumLevelY (-45.f, 100.f, 204.f, 6.f, -96.f) == Catch::Approx (202.f)); // halfway
    CHECK (ui::spectrumLevelY (20.f, 100.f, 204.f, 6.f, -96.f) == 100.f);                  // above the top
    CHECK (ui::spectrumLevelY (-140.f, 100.f, 204.f, 6.f, -96.f) == Catch::Approx (304.f)); // below the floor
}

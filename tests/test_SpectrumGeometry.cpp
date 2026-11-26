#include "ui/SpectrumGeometry.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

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

// ---------------------------------------------------------------------------------------------
// The red/blue band between the curves (ui::forEachBandPolygon, drawn by detail::fillDeltaBand).

namespace
{
using ui::BandPoint;
using Polygon = std::vector<BandPoint>;

// A plot 1000 px wide and 300 px high showing +6 dB at the top down to -96 dB at the bottom.
constexpr float kTop = 6.f, kBottom = -96.f, kPlotW = 1000.f, kPlotH = 300.f;

struct Curves
{
    std::vector<float> stems, ref;
};

float px (std::size_t i, std::size_t count) { return kPlotW * static_cast<float> (i) / static_cast<float> (count - 1); }
float py (float db) { return ui::spectrumLevelY (db, 0.f, kPlotH, kTop, kBottom); }

std::vector<Polygon> band (const Curves& c, bool louder)
{
    const std::size_t count = c.ref.size();
    std::vector<Polygon> out;
    ui::forEachBandPolygon (
        count, [&] (std::size_t i) { return px (i, count); }, [&] (std::size_t i) { return c.stems[i]; },
        [&] (std::size_t i) { return c.ref[i]; }, py, louder, [&] (const BandPoint* p, int n) { out.emplace_back (p, p + n); });
    return out;
}

double area (const Polygon& p) // shoelace, unsigned
{
    double a = 0.0;
    for (std::size_t k = 0; k < p.size(); ++k)
    {
        const auto& u = p[k];
        const auto& v = p[(k + 1) % p.size()];
        a += static_cast<double> (u.x) * v.y - static_cast<double> (v.x) * u.y;
    }
    return std::fabs (a) / 2.0;
}

double totalArea (const std::vector<Polygon>& ps)
{
    double a = 0.0;
    for (const auto& p : ps)
        a += area (p);
    return a;
}

/** The area the band should cover, in px^2, found independently by fine sampling: between the two
    piecewise-linear curves, on the stems-louder side or the quieter side. Gated points (both
    inputs below the gate) count as the curves meeting. All levels must lie inside the plot range. */
double expectedArea (const Curves& c, bool louder)
{
    const std::size_t count = c.ref.size();
    const double pxPerDb = kPlotH / (kTop - kBottom), segW = kPlotW / static_cast<double> (count - 1);
    const auto gap = [&] (std::size_t i) { return static_cast<double> (analysis::levelDeltaDb (c.stems[i], c.ref[i])); };
    double a = 0.0;
    constexpr int kSteps = 2000;
    for (std::size_t i = 0; i + 1 < count; ++i)
        for (int k = 0; k < kSteps; ++k)
        {
            const double t = (k + 0.5) / kSteps;
            const double d = gap (i) + (gap (i + 1) - gap (i)) * t;
            if (louder ? d > 0.0 : d < 0.0)
                a += std::fabs (d) * pxPerDb * segW / kSteps;
        }
    return a;
}

/** y of the reference line at x, interpolated between its points. */
float refLineY (const Curves& c, float x)
{
    const std::size_t count = c.ref.size();
    const float pos = std::clamp (x / kPlotW * static_cast<float> (count - 1), 0.f, static_cast<float> (count - 1));
    const auto i = std::min (static_cast<std::size_t> (pos), count - 2);
    const float t = pos - static_cast<float> (i);
    return py (c.ref[i] + (c.ref[i + 1] - c.ref[i]) * t);
}
} // namespace

TEST_CASE ("Band: identical curves draw no band", "[ui][geometry][band]")
{
    const Curves c { { -20.f, -30.f, -12.f, -40.f }, { -20.f, -30.f, -12.f, -40.f } };
    CHECK (band (c, true).empty());
    CHECK (band (c, false).empty());
}

TEST_CASE ("Band: stems louder everywhere is one red quad per segment, from the reference up to the stems", "[ui][geometry][band]")
{
    const Curves c { { -10.f, -15.f, -8.f }, { -20.f, -24.f, -18.f } };
    CHECK (band (c, false).empty());
    const auto red = band (c, true);
    REQUIRE (red.size() == 2);
    for (std::size_t i = 0; i < 2; ++i)
    {
        INFO ("segment " << i);
        REQUIRE (red[i].size() == 4);
        CHECK (red[i][0].x == px (i, 3));
        CHECK (red[i][0].y == py (c.ref[i]));
        CHECK (red[i][1].y == py (c.stems[i]));
        CHECK (red[i][2].x == px (i + 1, 3));
        CHECK (red[i][2].y == py (c.stems[i + 1]));
        CHECK (red[i][3].y == py (c.ref[i + 1]));
    }
    // Louder stems sit above the reference on screen (smaller y).
    CHECK (red[0][1].y < red[0][0].y);
}

TEST_CASE ("Band: where the stems cross the reference, red and blue meet exactly at the crossing", "[ui][geometry][band]")
{
    // Stems 6 dB over at the first point and 2 dB under at the second: the curves cross 3/4 of the way along.
    const Curves c { { -14.f, -32.f }, { -20.f, -30.f } };
    const auto red = band (c, true), blue = band (c, false);
    REQUIRE (red.size() == 1);
    REQUIRE (blue.size() == 1);
    REQUIRE (red[0].size() == 3);
    REQUIRE (blue[0].size() == 3);

    const BandPoint crossRed = red[0][2], crossBlue = blue[0][0];
    CHECK (crossRed.x == crossBlue.x);
    CHECK (crossRed.y == crossBlue.y);
    CHECK (crossRed.x == Catch::Approx (0.75f * kPlotW));
    // The crossing lies on both lines: the reference and the stems are both at -27.5 dB there.
    CHECK (crossRed.y == Catch::Approx (py (-27.5f)));
    CHECK (red[0][1].y == py (-14.f));
    CHECK (blue[0][1].y == py (-32.f));
}

TEST_CASE ("Band: near-silent points draw nothing, and the band closes onto the reference beside them", "[ui][geometry][band]")
{
    const float quiet = analysis::kDeltaGateDb - 5.f;
    // Gated, gated, stems 10 dB over, gated.
    const Curves c { { quiet, quiet - 3.f, -30.f, quiet }, { quiet - 2.f, quiet, -40.f, quiet - 1.f } };
    CHECK (band (c, false).empty());
    const auto red = band (c, true);
    REQUIRE (red.size() == 2); // only the two segments touching the loud point
    // Each is a triangle with its tip on the reference at the gated point.
    REQUIRE (red[0].size() == 3);
    CHECK (red[0][0].x == px (1, 4));
    CHECK (red[0][0].y == Catch::Approx (py (c.ref[1])));
    REQUIRE (red[1].size() == 3);
    CHECK (red[1][2].x == Catch::Approx (px (3, 4)));
    CHECK (red[1][2].y == Catch::Approx (py (c.ref[3])));
}

TEST_CASE ("Band: on wandering curves, red and blue cover exactly the area between the curves", "[ui][geometry][band]")
{
    // Pseudo-random curves that cross often, with stretches of near silence, all inside the plot range.
    Curves c;
    std::uint32_t seed = 12345;
    const auto rnd = [&] { seed = seed * 1664525u + 1013904223u; return static_cast<float> (seed >> 8) / 16777216.f; };
    for (std::size_t i = 0; i < 256; ++i)
    {
        const bool silent = (i / 20) % 5 == 4;
        const float base = silent ? analysis::kDeltaGateDb - 3.f : -60.f + 50.f * rnd();
        c.ref.push_back (base);
        c.stems.push_back (silent ? base - 3.f * rnd() : std::clamp (base + 12.f * (rnd() - 0.5f), -95.f, 5.f));
    }

    for (const bool louder : { true, false })
    {
        INFO (std::string (louder ? "red (stems louder)" : "blue (stems quieter)"));
        const auto polys = band (c, louder);
        CHECK (totalArea (polys) == Catch::Approx (expectedArea (c, louder)).epsilon (1e-3));

        // Every shape stays on its own side of the reference line (to a hundredth of a pixel) and inside its segment.
        for (const auto& p : polys)
            for (const auto& v : p)
            {
                const float r = refLineY (c, v.x);
                if (louder)
                    CHECK (v.y <= r + 0.01f);
                else
                    CHECK (v.y >= r - 0.01f);
                CHECK (v.x >= p.front().x - 1e-3f);
                CHECK (v.x - p.front().x <= kPlotW / 255.f + 1e-3f);
            }
    }
}

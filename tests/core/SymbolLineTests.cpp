#include "SymbolDrawing.h"
#include "TestSupport.h"

#include <plynth/core/Railings.h>
#include <plynth/core/detection/PlanSymbols.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using Catch::Approx;

namespace {

// Finds symbols with default settings at 100 pixels per metre.
SymbolProposals find(const GrayImage& img, SymbolParams params = {})
{
    SymbolProposals result = detectSymbols(img, kPpm, params);
    requireOk(result.status);
    return result;
}

// A balcony of the building drawn in the tests: the building is a room of walls from (0.5, 3.0) to (7.5, 7.0), and
// the balcony stands on its north side, from x 2.0 to 5.0 and up to y 1.0. Three thin sides are the railing.
void building(GrayImage& img)
{
    roomWalls(img, 0.5, 3.0, 7.5, 7.0);
}

// The balcony railing as a plain thin line.
void balconyLine(GrayImage& img, double stroke = 2.0)
{
    thinLine(img, 2.0, 2.9, 2.0, 1.0, stroke);
    thinLine(img, 2.0, 1.0, 5.0, 1.0, stroke);
    thinLine(img, 5.0, 1.0, 5.0, 2.9, stroke);
}

// Checks that a proposed railing runs round the balcony.
void requireBalconyRailing(const ProposedRailing& r)
{
    REQUIRE_FALSE(r.closed);
    REQUIRE(r.points.size() == 4);
    const auto closeTo = [&](const Vec2& p, double x, double y) { return std::hypot(p.x - x, p.y - y) < 0.12; };
    const bool forward = closeTo(r.points[0], 2.0, 2.9) && closeTo(r.points[1], 2.0, 1.0) && closeTo(r.points[2], 5.0, 1.0) && closeTo(r.points[3], 5.0, 2.9);
    const bool backward = closeTo(r.points[3], 2.0, 2.9) && closeTo(r.points[2], 2.0, 1.0) && closeTo(r.points[1], 5.0, 1.0) && closeTo(r.points[0], 5.0, 2.9);
    REQUIRE((forward || backward));
    REQUIRE(r.height == Approx(kDefaultDetectedRailingHeight));
    REQUIRE(r.style == "posts_rails");
    REQUIRE(r.score > 0.5);
}

}

TEST_CASE("a stair with an arrow is found with its start, direction and width", "[core][symbols][stairs]") {
    struct Case {
        double rotation;
    };
    for (double rotation : {0.0, 90.0, 180.0, 270.0, 40.0}) {
        DYNAMIC_SECTION("climbing at " << rotation) {
            GrayImage img = whiteCanvas(600, 600);
            stairSymbol(img, 3.0, 3.0, rotation, 1.0, 10, 0.27, true);
            const SymbolProposals r = find(img);
            REQUIRE(r.furniture.empty());
            REQUIRE(r.railings.empty());
            REQUIRE(r.stairs.size() == 1);
            const ProposedStair& s = r.stairs[0];
            REQUIRE(s.start.x == Approx(3.0).margin(0.1));
            REQUIRE(s.start.y == Approx(3.0).margin(0.1));
            REQUIRE(angleGap(s.rotation, rotation) < 4.0);
            REQUIRE(s.width == Approx(1.0).margin(0.1));
            REQUIRE(s.length == Approx(2.7).margin(0.1));
            REQUIRE(s.treads == 11);
            REQUIRE(s.going == Approx(0.27).margin(0.02));
            REQUIRE(s.arrow);
            REQUIRE(s.directionKnown);
            REQUIRE(s.score > 0.7);
            REQUIRE(s.accepted);
        }
    }
}

TEST_CASE("a stair is found at other widths and goings", "[core][symbols][stairs]") {
    struct Case {
        double width;
        int treads;
        double going;
    };
    for (const Case c : {Case{0.8, 8, 0.22}, Case{1.8, 14, 0.3}, Case{1.2, 5, 0.28}}) {
        DYNAMIC_SECTION("width " << c.width << " with " << c.treads << " treads") {
            GrayImage img = whiteCanvas(700, 700);
            stairSymbol(img, 3.5, 1.0, 0.0, c.width, c.treads, c.going, true);
            const SymbolProposals r = find(img);
            REQUIRE(r.stairs.size() == 1);
            REQUIRE(r.stairs[0].width == Approx(c.width).margin(0.1));
            REQUIRE(r.stairs[0].treads == c.treads + 1);
            REQUIRE(r.stairs[0].start.y == Approx(1.0).margin(0.1));
        }
    }
}

TEST_CASE("a stair with no arrow is found and its direction is marked as a guess", "[core][symbols][stairs]") {
    GrayImage img = whiteCanvas(600, 600);
    stairSymbol(img, 3.0, 2.0, 0.0, 1.0, 10, 0.27, false);
    const SymbolProposals r = find(img);
    REQUIRE(r.stairs.size() == 1);
    const ProposedStair& s = r.stairs[0];
    REQUIRE_FALSE(s.arrow);
    REQUIRE_FALSE(s.directionKnown);
    REQUIRE(s.width == Approx(1.0).margin(0.1));
    REQUIRE(s.start.x == Approx(3.0).margin(0.1));
    // The start is one end of the flight, 2.7 m long along the y axis.
    const bool bottom = std::fabs(s.start.y - 2.0) < 0.1;
    const bool top = std::fabs(s.start.y - 4.7) < 0.1;
    REQUIRE((bottom || top));
}

TEST_CASE("an arrow whose head is at the near end turns the climb round", "[core][symbols][stairs]") {
    GrayImage img = whiteCanvas(600, 600);
    // Climbing up the page: rotation 180, start at the lower end.
    stairSymbol(img, 3.0, 4.0, 180.0, 1.0, 9, 0.27, true);
    const SymbolProposals r = find(img);
    REQUIRE(r.stairs.size() == 1);
    REQUIRE(angleGap(r.stairs[0].rotation, 180.0) < 4.0);
    REQUIRE(r.stairs[0].start.y == Approx(4.0).margin(0.1));
}

TEST_CASE("lines that are not treads are not stairs", "[core][symbols][stairs]") {
    SECTION("unevenly spaced lines") {
        GrayImage img = whiteCanvas(600, 600);
        double y = 1.0;
        for (double gap : {0.15, 0.45, 0.2, 0.4, 0.17}) {
            thinLine(img, 2.5, y, 3.5, y);
            y += gap;
        }
        thinLine(img, 2.5, y, 3.5, y);
        thinLine(img, 2.5, 1.0, 2.5, y);
        thinLine(img, 3.5, 1.0, 3.5, y);
        REQUIRE(find(img).stairs.empty());
    }
    SECTION("only three lines") {
        GrayImage img = whiteCanvas(600, 600);
        stairSymbol(img, 3.0, 2.0, 0.0, 1.0, 2, 0.27, false);
        REQUIRE(find(img).stairs.empty());
    }
    SECTION("lines too far apart to be treads") {
        GrayImage img = whiteCanvas(600, 600);
        stairSymbol(img, 3.0, 0.5, 0.0, 1.0, 5, 0.8, false);
        REQUIRE(find(img).stairs.empty());
    }
    SECTION("a table with chairs is not a stair") {
        GrayImage img = whiteCanvas(600, 600);
        drawSymbol(img, "table_six", 3.0, 3.0, 2.4, 1.2, 0.0);
        const SymbolProposals r = find(img);
        REQUIRE(r.stairs.empty());
        REQUIRE(r.furniture.size() == 1);
    }
    SECTION("stairs can be switched off") {
        GrayImage img = whiteCanvas(600, 600);
        stairSymbol(img, 3.0, 2.0, 0.0, 1.0, 10, 0.27, true);
        SymbolParams p;
        p.stairs = false;
        REQUIRE(find(img, p).stairs.empty());
    }
}

TEST_CASE("a stair next to walls and furniture is found alone", "[core][symbols][stairs]") {
    GrayImage img = whiteCanvas(900, 700);
    roomWalls(img, 0.5, 0.5, 8.5, 6.5);
    stairSymbol(img, 1.4, 0.8, 0.0, 1.0, 10, 0.27, true);
    drawSymbol(img, "sofa_three", 5.0, 5.8, 2.2, 0.9, 180.0);
    SymbolParams p;
    p.footprints = false;
    const SymbolProposals r = find(img, p);
    REQUIRE(r.stairs.size() == 1);
    REQUIRE(r.stairs[0].start.x == Approx(1.4).margin(0.1));
    REQUIRE(r.furniture.size() == 1);
    REQUIRE(r.furniture[0].kind == "sofa");
}

TEST_CASE("a balcony railing is found as a line that runs out from the wall", "[core][symbols][railings]") {
    GrayImage img = whiteCanvas(900, 800);
    building(img);

    SECTION("a plain thin line") {
        balconyLine(img);
        const SymbolProposals r = find(img);
        REQUIRE(r.railings.size() == 1);
        requireBalconyRailing(r.railings[0]);
        REQUIRE_FALSE(r.railings[0].dashed);
        REQUIRE_FALSE(r.railings[0].doubleLine);
        REQUIRE(r.furniture.empty());
        REQUIRE(r.stairs.empty());
    }
    SECTION("a heavier thin line") {
        balconyLine(img, 4.0);
        const SymbolProposals r = find(img);
        REQUIRE(r.railings.size() == 1);
        requireBalconyRailing(r.railings[0]);
    }
    SECTION("a dashed line") {
        dashedLine(img, 2.0, 2.9, 2.0, 1.0);
        dashedLine(img, 2.0, 1.0, 5.0, 1.0);
        dashedLine(img, 5.0, 1.0, 5.0, 2.9);
        const SymbolProposals r = find(img);
        REQUIRE(r.railings.size() == 1);
        REQUIRE(r.railings[0].dashed);
        REQUIRE(r.railings[0].points.size() == 4);
        REQUIRE(r.railings[0].points[1].y == Approx(1.0).margin(0.12));
    }
    SECTION("a line with posts") {
        balconyLine(img);
        for (double y = 1.0; y <= 2.8; y += 0.6) {
            fillRect(img, 200 - 4, static_cast<int>(y * 100) - 4, 200 + 5, static_cast<int>(y * 100) + 5, 0);
            fillRect(img, 500 - 4, static_cast<int>(y * 100) - 4, 500 + 5, static_cast<int>(y * 100) + 5, 0);
        }
        for (double x = 2.6; x < 5.0; x += 0.6) fillRect(img, static_cast<int>(x * 100) - 4, 96, static_cast<int>(x * 100) + 5, 105, 0);
        const SymbolProposals r = find(img);
        REQUIRE(r.railings.size() == 1);
        REQUIRE(r.railings[0].points.size() == 4);
        REQUIRE(r.railings[0].posts);
    }
    SECTION("a double line") {
        for (double d : {-0.04, 0.04}) {
            thinLine(img, 2.0 + d, 2.9, 2.0 + d, 1.0 + d);
            thinLine(img, 2.0 + d, 1.0 + d, 5.0 + d, 1.0 + d);
            thinLine(img, 5.0 + d, 1.0 + d, 5.0 + d, 2.9);
        }
        const SymbolProposals r = find(img);
        REQUIRE(r.railings.size() == 1);
        REQUIRE(r.railings[0].doubleLine);
        REQUIRE(r.railings[0].points.size() == 4);
        REQUIRE(r.railings[0].points[1].y == Approx(1.0).margin(0.12));
        REQUIRE(r.railings[0].points[1].x == Approx(2.0).margin(0.12));
    }
    SECTION("a single straight run along a deck edge") {
        thinLine(img, 3.0, 2.9, 3.0, 1.5);
        const SymbolProposals r = find(img);
        REQUIRE(r.railings.size() == 1);
        REQUIRE(r.railings[0].points.size() == 2);
    }
    SECTION("the height is the one asked for") {
        balconyLine(img);
        SymbolParams p;
        p.railingHeight = 1.1;
        const SymbolProposals r = find(img, p);
        REQUIRE(r.railings.size() == 1);
        REQUIRE(r.railings[0].height == Approx(1.1));
    }
    SECTION("railings can be switched off") {
        balconyLine(img);
        SymbolParams p;
        p.railings = false;
        REQUIRE(find(img, p).railings.empty());
    }
}

TEST_CASE("a closed railing loop away from the walls is found as a closed railing", "[core][symbols][railings]") {
    GrayImage img = whiteCanvas(700, 700);
    thinLine(img, 2.0, 2.0, 5.0, 2.0);
    thinLine(img, 5.0, 2.0, 5.0, 5.0);
    thinLine(img, 5.0, 5.0, 2.0, 5.0);
    thinLine(img, 2.0, 5.0, 2.0, 2.0);
    const SymbolProposals r = find(img);
    REQUIRE(r.railings.size() == 1);
    REQUIRE(r.railings[0].closed);
    REQUIRE(r.railings[0].points.size() == 4);
}

TEST_CASE("thin lines that are not railings are left alone", "[core][symbols][railings]") {
    GrayImage img = whiteCanvas(900, 800);
    building(img);

    SECTION("a dimension line far from the walls") {
        thinLine(img, 0.5, 0.5, 7.5, 0.5);
        thinLine(img, 0.5, 0.4, 0.5, 0.6);
        thinLine(img, 7.5, 0.4, 7.5, 0.6);
        REQUIRE(find(img).railings.empty());
    }
    SECTION("a line inside a room") {
        thinLine(img, 3.0, 3.1, 3.0, 5.0);
        REQUIRE(find(img).railings.empty());
    }
    SECTION("a window symbol in a gap of the wall") {
        fillRect(img, 300, 290, 500, 310, 255);
        windowSymbol(img, 3.0, 3.0, 5.0, 3.0);
        REQUIRE(find(img).railings.empty());
    }
    SECTION("a door swing outside the building") {
        fillRect(img, 300, 290, 400, 310, 255);
        doorArc(img, 3.0, 2.9, 1.0, 2);
        REQUIRE(find(img).railings.empty());
    }
    SECTION("a line too short to be a railing") {
        thinLine(img, 3.0, 2.9, 3.0, 2.5);
        REQUIRE(find(img).railings.empty());
    }
}

TEST_CASE("a balcony and a stair and a sofa are each found once", "[core][symbols][plan]") {
    GrayImage img = whiteCanvas(1000, 800);
    building(img);
    balconyLine(img);
    stairSymbol(img, 6.5, 3.5, 0.0, 1.0, 9, 0.27, true);
    drawSymbol(img, "sofa_three", 3.5, 6.4, 2.2, 0.9, 180.0);
    SymbolParams p;
    p.footprints = false;
    const SymbolProposals r = find(img, p);
    REQUIRE(r.railings.size() == 1);
    REQUIRE(r.stairs.size() == 1);
    REQUIRE(r.furniture.size() == 1);
    REQUIRE(r.furniture[0].kind == "sofa");
    requireBalconyRailing(r.railings[0]);
}

TEST_CASE("proposed railings pass the railing checks", "[core][symbols][railings]") {
    GrayImage img = whiteCanvas(900, 800);
    building(img);
    balconyLine(img);
    const SymbolProposals r = find(img);
    REQUIRE(r.railings.size() == 1);
    Railing railing;
    for (const Vec2& p : r.railings[0].points) railing.points.push_back({p.x, p.y});
    railing.height = r.railings[0].height;
    railing.style = r.railings[0].style;
    requireOk(checkRailing(railing));
    requireOk(checkSymbolProposals(r));
}

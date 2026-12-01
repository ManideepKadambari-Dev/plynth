#include "SymbolDrawing.h"
#include "TestSupport.h"

#include <plynth/core/detection/PlanSymbols.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <numbers>
#include <set>
#include <stop_token>
#include <string>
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

// A symbol to draw alone, with the size to draw it at. How far its direction may be read as the same (its
// symmetry) comes from the symbol set.
struct Pose {
    const char* id;
    const char* kind;
    double width;
    double depth;
};

const std::vector<Pose>& poses()
{
    static const std::vector<Pose> all = {
        {"bed_double", "bed", 1.6, 2.0},
        {"bed_single", "bed", 0.95, 2.0},
        {"sofa_three", "sofa", 2.2, 0.9},
        {"sofa_two", "sofa", 1.5, 0.9},
        {"table_four", "table", 1.6, 1.2},
        {"table_six", "table", 2.4, 1.2},
        {"table_square", "table", 1.3, 1.3},
        {"table_round", "table", 1.4, 1.4},
        {"toilet", "toilet", 0.4, 0.7},
        {"basin", "basin", 0.6, 0.5},
        {"bath", "bath", 0.8, 1.7},
        {"shower", "shower", 0.9, 0.9},
        {"kitchen_counter_sink", "kitchen_counter", 2.0, 0.6},
        {"kitchen_counter_cabinets", "kitchen_counter", 2.4, 0.6},
        {"stove", "stove", 0.6, 0.6},
        {"fridge", "fridge", 0.7, 0.7},
    };
    return all;
}

}

TEST_CASE("the built-in symbol set registers itself", "[core][symbols][registry]") {
    const std::vector<std::string> kinds = symbolKinds();
    for (const char* kind : {"bed", "sofa", "table", "toilet", "basin", "bath", "shower", "kitchen_counter", "stove", "fridge"}) {
        INFO(kind);
        REQUIRE(std::find(kinds.begin(), kinds.end(), kind) != kinds.end());
    }
    for (const Pose& p : poses()) {
        INFO(p.id);
        const Symbol* s = findSymbol(p.id);
        REQUIRE(s);
        REQUIRE(s->kind() == p.kind);
        REQUIRE_FALSE(s->name().empty());
        REQUIRE(s->minWidth() < s->maxWidth());
        REQUIRE(s->minDepth() < s->maxDepth());
        REQUIRE(s->height() > 0.0);
        REQUIRE(s->rotationPeriod() > 0.0);
        REQUIRE(s->rotationPeriod() <= 360.0);
        REQUIRE(std::fmod(360.0, s->rotationPeriod()) == 0.0);
    }
    const std::vector<const Symbol*> all = allSymbols();
    for (std::size_t i = 1; i < all.size(); ++i) REQUIRE(all[i - 1]->id() < all[i]->id());
}

TEST_CASE("a symbol with a taken or badly formed id is dropped", "[core][symbols][registry]") {
    class Fake : public Symbol {
    public:
        Fake(std::string id, std::string kind) : id_(std::move(id)), kind_(std::move(kind)) {}
        std::string_view id() const override { return id_; }
        std::string_view kind() const override { return kind_; }
        std::string_view name() const override { return "Fake"; }
        double minWidth() const override { return 1.0; }
        double maxWidth() const override { return 2.0; }
        double minDepth() const override { return 1.0; }
        double maxDepth() const override { return 2.0; }
        double height() const override { return 1.0; }
        void draw(SymbolCanvas& c) const override { c.box(0, 0, 1, 1); }

    private:
        std::string id_;
        std::string kind_;
    };
    REQUIRE_FALSE(registerSymbol(std::make_unique<Fake>("bed_double", "bed")));
    REQUIRE_FALSE(registerSymbol(std::make_unique<Fake>("Bad Id", "bed")));
    REQUIRE_FALSE(registerSymbol(std::make_unique<Fake>("fine_id", "Bad Kind")));
    REQUIRE_FALSE(registerSymbol(nullptr));
    REQUIRE(findSymbol("fine_id") == nullptr);
}

TEST_CASE("checkSymbolParams refuses numbers that make no sense", "[core][symbols][params]") {
    REQUIRE(checkSymbolParams({}).ok());
    SymbolParams p;
    p.sensitivity = 1.5;
    REQUIRE(checkSymbolParams(p).code == ErrorCode::InvalidValue);
    p = {};
    p.minScore = -0.1;
    REQUIRE(checkSymbolParams(p).code == ErrorCode::InvalidValue);
    p = {};
    p.minWallThickness = 0.0;
    REQUIRE(checkSymbolParams(p).code == ErrorCode::InvalidValue);
    p = {};
    p.railingHeight = 5.0;
    REQUIRE(checkSymbolParams(p).code == ErrorCode::InvalidValue);
    p = {};
    p.railingHeight = std::nan("");
    REQUIRE(checkSymbolParams(p).code == ErrorCode::InvalidValue);
}

TEST_CASE("detectSymbols refuses a bad scale and an empty image", "[core][symbols][params]") {
    GrayImage img = whiteCanvas(100, 100);
    REQUIRE(detectSymbols(img, 0.0, {}).status.code == ErrorCode::InvalidValue);
    REQUIRE(detectSymbols(img, std::nan(""), {}).status.code == ErrorCode::InvalidValue);
    REQUIRE(detectSymbols(GrayImage{}, 100.0, {}).status.code == ErrorCode::ImageError);
    SymbolParams bad;
    bad.minScore = 2.0;
    REQUIRE(detectSymbols(img, 100.0, bad).status.code == ErrorCode::InvalidValue);
}

TEST_CASE("a blank plan has nothing to propose", "[core][symbols]") {
    const SymbolProposals r = find(whiteCanvas(600, 600));
    REQUIRE(r.furniture.empty());
    REQUIRE(r.railings.empty());
    REQUIRE(r.stairs.empty());
    REQUIRE(r.imageWidth == 600);
    REQUIRE(r.pixelsPerMetre == Approx(100.0));
}

TEST_CASE("every symbol is found at its place, size and direction", "[core][symbols][furniture]") {
    for (const Pose& p : poses()) {
        for (double rotation : {0.0, 90.0, 180.0, 270.0, 33.0}) {
            DYNAMIC_SECTION(p.id << " turned " << rotation) {
                GrayImage img = whiteCanvas(500, 500);
                drawSymbol(img, p.id, 2.5, 2.4, p.width, p.depth, rotation);
                const SymbolProposals r = find(img);
                REQUIRE(r.furniture.size() == 1);
                const ProposedFurniture& f = r.furniture[0];
                REQUIRE(f.kind == p.kind);
                REQUIRE(f.centre.x == Approx(2.5).margin(0.06));
                REQUIRE(f.centre.y == Approx(2.4).margin(0.06));
                // The size is the drawn size, or the same turned a quarter for a symbol that looks the same
                // that way.
                const double period = findSymbol(p.id)->rotationPeriod();
                const bool quarter = period <= 90.0;
                const bool same = f.width == Approx(p.width).margin(0.1) && f.depth == Approx(p.depth).margin(0.1);
                const bool turned = f.width == Approx(p.depth).margin(0.1) && f.depth == Approx(p.width).margin(0.1);
                REQUIRE((same || (quarter && turned)));
                REQUIRE(f.score >= kDefaultSymbolMinScore);
                REQUIRE(f.score <= 1.0);
                REQUIRE(f.rotation >= 0.0);
                REQUIRE(f.rotation < 360.0);
                REQUIRE(f.height > 0.0);
                REQUIRE(f.asset.empty());
                if (same) {
                    const double gap = std::fmod(angleGap(f.rotation, rotation), period);
                    REQUIRE(std::min(gap, period - gap) < 4.0);
                    REQUIRE(f.rotation < period);
                }
            }
        }
    }
}

TEST_CASE("furniture is found at other scales and with other line weights", "[core][symbols][furniture]") {
    SECTION("a small and a big bed") {
        for (double scale : {0.8, 1.15}) {
            GrayImage img = whiteCanvas(500, 500);
            drawSymbol(img, "bed_double", 2.5, 2.5, 1.6 * scale, 2.0 * scale, 0.0);
            const SymbolProposals r = find(img);
            REQUIRE(r.furniture.size() == 1);
            REQUIRE(r.furniture[0].kind == "bed");
            REQUIRE(r.furniture[0].width == Approx(1.6 * scale).margin(0.1));
            REQUIRE(r.furniture[0].depth == Approx(2.0 * scale).margin(0.1));
        }
    }
    SECTION("thin and heavy lines") {
        for (double stroke : {1.0, 3.0, 4.0}) {
            GrayImage img = whiteCanvas(500, 500);
            drawSymbol(img, "sofa_three", 2.5, 2.5, 2.2, 0.9, 90.0, stroke);
            const SymbolProposals r = find(img);
            REQUIRE(r.furniture.size() == 1);
            REQUIRE(r.furniture[0].kind == "sofa");
        }
    }
    SECTION("the same plan at half the resolution") {
        GrayImage img = whiteCanvas(500, 500);
        drawSymbol(img, "toilet", 2.5, 2.5, 0.4, 0.7, 0.0, 2.0);
        // Take every second pixel to make a 50 pixels per metre plan.
        GrayImage half = whiteCanvas(250, 250);
        for (int y = 0; y < 250; ++y) {
            for (int x = 0; x < 250; ++x) {
                const std::size_t a = static_cast<std::size_t>(2 * y) * 500 + static_cast<std::size_t>(2 * x);
                const std::size_t b = static_cast<std::size_t>(2 * y + 1) * 500 + static_cast<std::size_t>(2 * x + 1);
                half.pixels[static_cast<std::size_t>(y) * 250 + static_cast<std::size_t>(x)] = std::min(img.pixels[a], img.pixels[b]);
            }
        }
        SymbolProposals r = detectSymbols(half, 50.0, {});
        requireOk(r.status);
        REQUIRE(r.furniture.size() == 1);
        REQUIRE(r.furniture[0].kind == "toilet");
        REQUIRE(r.furniture[0].centre.x == Approx(2.5).margin(0.08));
    }
}

TEST_CASE("the direction of an asymmetric symbol follows its front", "[core][symbols][furniture]") {
    // A bed with its head at the top of the image faces down: rotation 0. Turn it and the front turns with it.
    struct Case {
        double rotation;
    };
    for (double rotation : {0.0, 90.0, 180.0, 270.0}) {
        DYNAMIC_SECTION("bed at " << rotation) {
            GrayImage img = whiteCanvas(500, 500);
            drawSymbol(img, "bed_double", 2.5, 2.5, 1.6, 2.0, rotation);
            const SymbolProposals r = find(img);
            REQUIRE(r.furniture.size() == 1);
            REQUIRE(angleGap(r.furniture[0].rotation, rotation) < 4.0);
        }
    }
}

TEST_CASE("a mirrored symbol is found with the same direction", "[core][symbols][furniture]") {
    GrayImage img = whiteCanvas(500, 500);
    // Mirror a sofa by drawing its dividers from the other side: draw on a canvas and flip the pixels.
    drawSymbol(img, "sofa_two", 2.5, 2.5, 1.5, 0.9, 0.0);
    GrayImage flipped = img;
    for (int y = 0; y < 500; ++y) {
        for (int x = 0; x < 500; ++x) {
            flipped.pixels[static_cast<std::size_t>(y) * 500 + static_cast<std::size_t>(x)] =
                img.pixels[static_cast<std::size_t>(y) * 500 + static_cast<std::size_t>(499 - x)];
        }
    }
    const SymbolProposals r = find(flipped);
    REQUIRE(r.furniture.size() == 1);
    REQUIRE(r.furniture[0].kind == "sofa");
    REQUIRE(angleGap(r.furniture[0].rotation, 0.0) < 4.0);
}

TEST_CASE("furniture can be switched off", "[core][symbols][furniture]") {
    GrayImage img = whiteCanvas(500, 500);
    drawSymbol(img, "bed_double", 2.5, 2.5, 1.6, 2.0, 0.0);
    SymbolParams p;
    p.furniture = false;
    REQUIRE(find(img, p).furniture.empty());
}

TEST_CASE("a higher minimum score drops weak matches", "[core][symbols][furniture]") {
    GrayImage img = whiteCanvas(500, 500);
    drawSymbol(img, "bed_double", 2.5, 2.5, 1.6, 2.0, 0.0);
    // Wipe out a pillow to weaken the match.
    fillRect(img, 270, 150, 340, 200, 255);
    SymbolParams strict;
    strict.minScore = 0.99;
    REQUIRE(find(img, strict).furniture.empty());
}

TEST_CASE("marks that are not furniture are left alone", "[core][symbols][furniture]") {
    SECTION("text sized strokes") {
        GrayImage img = whiteCanvas(500, 300);
        for (int i = 0; i < 8; ++i) {
            const double x = 0.5 + 0.3 * i;
            thinLine(img, x, 1.0, x + 0.1, 1.0, 2.0);
            thinLine(img, x, 1.0, x, 1.2, 2.0);
            thinLine(img, x + 0.1, 1.0, x + 0.1, 1.2, 2.0);
        }
        const SymbolProposals r = find(img);
        REQUIRE(r.furniture.empty());
        REQUIRE(r.railings.empty());
        REQUIRE(r.stairs.empty());
    }
    SECTION("a door swing is not furniture") {
        GrayImage img = whiteCanvas(500, 500);
        wall(img, 0.5, 2.5, 4.5, 2.5);
        fillRect(img, 200, 240, 300, 260, 255);
        doorArc(img, 2.0, 2.5, 0.9, 2);
        const SymbolProposals r = find(img);
        REQUIRE(r.furniture.empty());
    }
    SECTION("a window symbol is not furniture") {
        GrayImage img = whiteCanvas(500, 500);
        wall(img, 0.5, 2.5, 1.5, 2.5);
        wall(img, 3.0, 2.5, 4.5, 2.5);
        windowSymbol(img, 1.5, 2.5, 3.0, 2.5);
        const SymbolProposals r = find(img);
        REQUIRE(r.furniture.empty());
        REQUIRE(r.railings.empty());
    }
}

TEST_CASE("furniture drawn in a room of walls is found next to the walls", "[core][symbols][furniture]") {
    // A 5 by 4 m bedroom with a double bed whose head touches the north wall, a door and a window.
    GrayImage img = whiteCanvas(700, 600);
    roomWalls(img, 0.5, 0.5, 5.5, 4.5);
    // The bed's head edge lies against the inside face of the north wall at y = 0.6.
    drawSymbol(img, "bed_double", 3.0, 1.7, 1.6, 2.2, 0.0);
    SymbolProposals r = find(img);
    REQUIRE(r.furniture.size() == 1);
    REQUIRE(r.furniture[0].kind == "bed");
    REQUIRE(r.furniture[0].centre.x == Approx(3.0).margin(0.08));
    REQUIRE(r.furniture[0].centre.y == Approx(1.7).margin(0.08));
}

TEST_CASE("a flat with several rooms gives each piece of furniture once and nothing else", "[core][symbols][furniture][plan]") {
    GrayImage img = whiteCanvas(1300, 700);
    // Three rooms in a row: bedroom, bathroom, living room.
    roomWalls(img, 0.5, 0.5, 4.5, 4.5);
    wall(img, 4.5, 0.5, 4.5, 4.5);
    roomWalls(img, 4.5, 0.5, 7.5, 4.5);
    roomWalls(img, 7.5, 0.5, 12.5, 6.0);
    // Door gaps with swing arcs and windows.
    fillRect(img, 450 - 12, 100 + 100, 450 + 12, 100 + 190, 255);
    doorArc(img, 4.5, 2.0, 0.9, 1);
    fillRect(img, 100, 30, 250, 70, 255);
    windowSymbol(img, 1.0, 0.5, 2.5, 0.5);
    fillRect(img, 800, 30, 950, 70, 255);
    windowSymbol(img, 8.0, 0.5, 9.5, 0.5);
    // Furniture.
    drawSymbol(img, "bed_double", 2.5, 2.3, 1.6, 2.0, 0.0);
    drawSymbol(img, "toilet", 5.0, 1.0, 0.4, 0.7, 0.0);
    drawSymbol(img, "basin", 6.4, 0.95, 0.6, 0.45, 0.0);
    drawSymbol(img, "bath", 6.9, 3.4, 0.8, 1.7, 0.0);
    drawSymbol(img, "sofa_three", 10.0, 4.8, 2.2, 0.9, 180.0);
    drawSymbol(img, "table_four", 10.0, 2.2, 1.6, 1.2, 0.0);
    SymbolParams p;
    p.footprints = false;
    const SymbolProposals r = find(img, p);
    std::multiset<std::string> kinds;
    for (const ProposedFurniture& f : r.furniture) kinds.insert(f.kind);
    REQUIRE(kinds == std::multiset<std::string>{"bed", "toilet", "basin", "bath", "sofa", "table"});
    REQUIRE(r.railings.empty());
    REQUIRE(r.stairs.empty());
}

TEST_CASE("closed shapes inside rooms that match nothing become plain footprints", "[core][symbols][footprint]") {
    GrayImage img = whiteCanvas(800, 600);
    roomWalls(img, 0.5, 0.5, 7.5, 5.5);
    // A narrow cupboard: a plain box with one diagonal, 1.2 by 0.35 m, turned a little. It is shallower than any
    // symbol (the counters start at 0.5 m deep), so it cannot be read as one.
    const double r = 20.0 * std::numbers::pi / 180.0;
    const double c = std::cos(r);
    const double s = std::sin(r);
    const auto corner = [&](double u, double v) { return std::pair<double, double>{3.0 + u * c - v * s, 2.5 + u * s + v * c}; };
    const auto a = corner(-0.6, -0.175);
    const auto b = corner(0.6, -0.175);
    const auto d = corner(0.6, 0.175);
    const auto e = corner(-0.6, 0.175);
    thinLine(img, a.first, a.second, b.first, b.second);
    thinLine(img, b.first, b.second, d.first, d.second);
    thinLine(img, d.first, d.second, e.first, e.second);
    thinLine(img, e.first, e.second, a.first, a.second);
    thinLine(img, a.first, a.second, d.first, d.second);
    // A tiny closed shape that is too small to be furniture.
    thinLine(img, 5.0, 4.0, 5.1, 4.0);
    thinLine(img, 5.1, 4.0, 5.1, 4.1);
    thinLine(img, 5.1, 4.1, 5.0, 4.1);
    thinLine(img, 5.0, 4.1, 5.0, 4.0);
    const SymbolProposals found = find(img);
    REQUIRE(found.furniture.size() == 1);
    const ProposedFurniture& f = found.furniture[0];
    REQUIRE(f.kind == kFootprintKind);
    REQUIRE(f.symbol.empty());
    REQUIRE(f.asset.empty());
    REQUIRE(f.centre.x == Approx(3.0).margin(0.06));
    REQUIRE(f.centre.y == Approx(2.5).margin(0.06));
    const bool longWide = f.width == Approx(1.2).margin(0.08) && f.depth == Approx(0.35).margin(0.08);
    const bool longDeep = f.width == Approx(0.35).margin(0.08) && f.depth == Approx(1.2).margin(0.08);
    REQUIRE((longWide || longDeep));
    REQUIRE(f.height > 0.0);

    SECTION("footprints can be switched off") {
        SymbolParams p;
        p.footprints = false;
        REQUIRE(find(img, p).furniture.empty());
    }
    SECTION("the same shape outside every room is left alone") {
        GrayImage outside = whiteCanvas(800, 600);
        roomWalls(outside, 0.5, 0.5, 3.0, 3.0);
        thinLine(outside, 5.0, 3.0, 6.2, 3.0);
        thinLine(outside, 6.2, 3.0, 6.2, 3.35);
        thinLine(outside, 6.2, 3.35, 5.0, 3.35);
        thinLine(outside, 5.0, 3.35, 5.0, 3.0);
        REQUIRE(find(outside).furniture.empty());
    }
    SECTION("rooms given by the caller are used instead of the wall detector") {
        GrayImage plain = whiteCanvas(800, 600);
        thinLine(plain, 5.0, 3.0, 6.2, 3.0);
        thinLine(plain, 6.2, 3.0, 6.2, 3.35);
        thinLine(plain, 6.2, 3.35, 5.0, 3.35);
        thinLine(plain, 5.0, 3.35, 5.0, 3.0);
        REQUIRE(find(plain).furniture.empty());
        SymbolParams p;
        p.roomRings = {{{4.0, 2.0}, {7.0, 2.0}, {7.0, 5.0}, {4.0, 5.0}}};
        const SymbolProposals r = find(plain, p);
        REQUIRE(r.furniture.size() == 1);
        REQUIRE(r.furniture[0].kind == kFootprintKind);
    }
}

TEST_CASE("symbol detection stops when asked", "[core][symbols]") {
    GrayImage img = whiteCanvas(500, 500);
    drawSymbol(img, "bed_double", 2.5, 2.5, 1.6, 2.0, 0.0);
    std::stop_source source;
    source.request_stop();
    const SymbolProposals r = detectSymbols(img, kPpm, {}, source.get_token());
    requireOk(r.status);
    REQUIRE(r.cancelled);
    REQUIRE(r.furniture.empty());
}

TEST_CASE("symbol detection gives the same answer twice", "[core][symbols]") {
    GrayImage img = whiteCanvas(700, 600);
    roomWalls(img, 0.5, 0.5, 5.5, 4.5);
    drawSymbol(img, "bed_double", 3.0, 2.0, 1.6, 2.0, 90.0);
    drawSymbol(img, "toilet", 1.2, 1.2, 0.4, 0.7, 0.0);
    const SymbolProposals a = find(img);
    const SymbolProposals b = find(img);
    REQUIRE(a.furniture == b.furniture);
    REQUIRE(a.railings == b.railings);
    REQUIRE(a.stairs == b.stairs);
}

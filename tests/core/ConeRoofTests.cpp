#include "RoofShapeChecks.h"

#include <plynth/core/Geometry.h>
#include <plynth/core/Roofs.h>
#include <plynth/core/RoundTowers.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using namespace plynth::test::roofshape;
using Catch::Approx;

namespace {

const std::vector<double> kOneLevel{0.0};
constexpr double kBase = 3.2;

// The tangent of an angle in degrees.
double tanOf(double degrees)
{
    return std::tan(degrees * std::numbers::pi / 180.0);
}

// Sets the plan's roof default to a cone.
void coneRoof(Plan& plan, double overhang, double pitch)
{
    plan.roof.type = "cone";
    plan.roof.pitch = pitch;
    plan.roof.overhang = overhang;
}

// A plan of one room whose wall centre line is a regular polygon of count corners, radius 4 m round (5, 5).
Plan polygonPlan(int count)
{
    Plan plan = makeNewProject().plan;
    std::vector<Vec2> points;
    for (int k = 0; k < count; ++k) {
        const double a = 2.0 * std::numbers::pi * k / count;
        points.push_back({5.0 + 4.0 * std::cos(a), 5.0 + 4.0 * std::sin(a)});
    }
    addOutlineRoom(plan.floors[0], points);
    return plan;
}

// A plan of one round room of curved walls (a round tower one floor high), radius 4 m round (5, 5), 0.2 m thick.
Plan roundHutPlan(int arcs = 4)
{
    Project project = makeNewProject();
    RoundTower tower;
    tower.centre = {5.0, 5.0};
    tower.radius = 4.0;
    tower.thickness = 0.2;
    tower.arcs = arcs;
    tower.fromFloor = project.plan.floors.front().id;
    tower.toFloor = project.plan.floors.front().id;
    AddRoundTowerCommand add(tower);
    REQUIRE(add.apply(project).ok());
    return project.plan;
}

// The angle in degrees of a face from level.
double slopeOf(const RoofFace& face)
{
    const Vec3 n = newellOf(face.outline);
    const double len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
    return std::acos(std::clamp(n.z / len, -1.0, 1.0)) * 180.0 / std::numbers::pi;
}

// Builds the roof of the plan's one floor and checks it is a cone the way every roof type is checked.
FloorRoofs checkedCone(const Plan& plan, double overhang)
{
    const FloorRoofs r = floorRoofs(plan, 0, kOneLevel);
    REQUIRE(r.roofs.size() == 1);
    CHECK(r.roofs[0].type == "cone");
    CHECK(r.problems.empty());
    checkFaces(r.roofs);
    checkCoversEaves(plan, 0, r.roofs, overhang);
    checkEdgesOnEaves(plan, 0, r.roofs, overhang);
    checkHulls(plan, 0, r.roofs);
    return r;
}

// The number of faces with a corner within 1e-4 m of the highest point of them all.
int facesAtTop(const std::vector<RoofFace>& faces)
{
    const double top = topOf(faces);
    int count = 0;
    for (const RoofFace& face : faces) {
        const bool at = std::any_of(face.outline.begin(), face.outline.end(),
                                    [top](const Vec3& p) { return std::fabs(p.z - top) < 1e-4; });
        if (at) ++count;
    }
    return count;
}

}

TEST_CASE("the cone roof is registered with the fields it uses", "[roofs][cone]")
{
    const RoofType* cone = findRoofType("cone");
    REQUIRE(cone != nullptr);
    CHECK(cone->name() == "Cone");
    CHECK(cone->sortKey() == 86);
    CHECK(cone->usesPitch());
    CHECK(cone->usesOverhang());
    CHECK_FALSE(cone->usesDirection());
    CHECK_FALSE(cone->usesParapet());
    CHECK_FALSE(cone->usesRise());
    CHECK(cone->fallback() == "hip");

    std::vector<std::string> ids;
    for (const RoofType* type : allRoofTypes()) ids.emplace_back(type->id());
    const auto at = [&](const char* id) { return std::find(ids.begin(), ids.end(), id) - ids.begin(); };
    CHECK(at("bow") < at("cone"));

    RoofSettings settings;
    settings.type = "cone";
    settings.pitch = 40.0;
    CHECK(checkRoofSettings(settings).ok());
    settings.pitch = 2.0;
    CHECK_FALSE(checkRoofSettings(settings).ok());
}

TEST_CASE("a cone over regular polygons of 6 to 64 sides has one face per side at the pitch", "[roofs][cone][edges]")
{
    for (const int sides : {6, 8, 12, 16, 24, 32, 48, 64}) {
        for (const double pitch : {20.0, 45.0, 70.0}) {
            INFO("sides " << sides << " pitch " << pitch);
            Plan plan = polygonPlan(sides);
            coneRoof(plan, 0.4, pitch);
            const FloorRoofs r = checkedCone(plan, 0.4);
            const std::vector<RoofFace> covering = facesOf(r.roofs, RoofPart::Covering);
            CHECK(static_cast<int>(covering.size()) == sides);
            CHECK(facesAtTop(covering) == sides);
            for (const RoofFace& face : covering) CHECK(slopeOf(face) == Approx(pitch).margin(1e-3));
            const double apothem = 4.0 * std::cos(std::numbers::pi / sides) + 0.1;
            CHECK(topOf(covering) == Approx(kBase + tanOf(pitch) * apothem).margin(1e-3));
        }
    }
}

TEST_CASE("a round hut of curved walls gets a cone of full detail", "[roofs][cone][edges]")
{
    for (const int arcs : {2, 3, 4, 7, 16}) {
        INFO("arcs " << arcs);
        Plan plan = roundHutPlan(arcs);
        coneRoof(plan, 0.5, 45.0);
        const FloorRoofs r = checkedCone(plan, 0.5);
        const std::vector<RoofFace> covering = facesOf(r.roofs, RoofPart::Covering);
        CHECK(covering.size() >= 16);
        CHECK(facesAtTop(covering) == static_cast<int>(covering.size()));
        double steepest = 0.0;
        for (const RoofFace& face : covering) {
            CHECK(slopeOf(face) <= 45.0 + 1e-6);
            steepest = std::max(steepest, slopeOf(face));
        }
        CHECK(steepest == Approx(45.0).margin(1e-6));
        const double top = topOf(covering);
        CHECK(top <= kBase + 4.1 + 1e-6);
        CHECK(top >= kBase + 0.95 * 4.1);
        CHECK_FALSE(facesOf(r.roofs, RoofPart::Underside).empty());
        CHECK_FALSE(facesOf(r.roofs, RoofPart::Edge).empty());
    }
}

TEST_CASE("a cone fits rectangles and outlines seen whole from the middle", "[roofs][cone][edges]")
{
    for (const double overhang : {0.0, 0.3, 1.0}) {
        INFO("overhang " << overhang);
        Plan rectangle = rectanglePlan();
        coneRoof(rectangle, overhang, 30.0);
        const FloorRoofs box = checkedCone(rectangle, overhang);
        CHECK(facesOf(box.roofs, RoofPart::Covering).size() == 4);
        CHECK(topOf(facesOf(box.roofs, RoofPart::Covering)) == Approx(kBase + 2.0 * kTan30).margin(1e-6));

        Plan l = lPlan();
        coneRoof(l, overhang, 30.0);
        const FloorRoofs lRoof = checkedCone(l, overhang);
        CHECK(facesOf(lRoof.roofs, RoofPart::Covering).size() >= 6);
        CHECK(facesAtTop(facesOf(lRoof.roofs, RoofPart::Covering)) >= 6);
        for (const RoofFace& face : facesOf(lRoof.roofs, RoofPart::Covering)) CHECK(slopeOf(face) <= 30.0 + 1e-6);
    }
}

TEST_CASE("a cone falls back to a hip on outlines its middle does not see whole", "[roofs][cone][edges]")
{
    // A thin L: arms 1 m wide and 10 m long, whose middle lies outside both arms.
    Plan thin = makeNewProject().plan;
    addOutlineRoom(thin.floors[0], {{0.1, 0.1}, {9.9, 0.1}, {9.9, 0.9}, {0.9, 0.9}, {0.9, 9.9}, {0.1, 9.9}});
    coneRoof(thin, 0.3, 30.0);
    const FloorRoofs r = floorRoofs(thin, 0, kOneLevel);
    REQUIRE(r.roofs.size() == 1);
    CHECK(r.roofs[0].type == "hip");
    REQUIRE(r.problems.size() == 1);
    CHECK(r.problems[0].code == "roof_type_fallback");
    CHECK(r.problems[0].message.find("cone") != std::string::npos);
    checkFaces(r.roofs);
}

TEST_CASE("a cone on a far off place and a turned outline keeps one apex", "[roofs][cone][edges]")
{
    for (const double shift : {0.0, 1000.0}) {
        for (const double turn : {0.0, 17.0}) {
            INFO("shift " << shift << " turn " << turn);
            Plan plan = makeNewProject().plan;
            std::vector<Vec2> points;
            for (int k = 0; k < 24; ++k) {
                const double a = 2.0 * std::numbers::pi * k / 24.0 + turn * std::numbers::pi / 180.0;
                points.push_back({shift + 5.0 + 3.0 * std::cos(a), shift + 5.0 + 3.0 * std::sin(a)});
            }
            addOutlineRoom(plan.floors[0], points);
            coneRoof(plan, 0.3, 35.0);
            const FloorRoofs r = checkedCone(plan, 0.3);
            const std::vector<RoofFace> covering = facesOf(r.roofs, RoofPart::Covering);
            CHECK(covering.size() == 24);
            CHECK(facesAtTop(covering) == 24);
        }
    }
}

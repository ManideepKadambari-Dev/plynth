#include "OlderFormats.h"
#include "RoomFixtures.h"
#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/BuildGeometry.h>
#include <plynth/core/Geometry.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/StairAssets.h>
#include <plynth/core/StairRailings.h>
#include <plynth/core/Stairs.h>
#include <plynth/core/catalog/StairAssetInfo.h>
#include <plynth/core/commands/StairAssetCommands.h>
#include <plynth/core/commands/StairCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using Catch::Approx;

namespace {

// Two floors of ceiling 3.0 and slab 0.2 (a rise of 3.2) with one stair on the lower floor.
Plan twoFloorPlan(const Stair& stair)
{
    Plan plan;
    Floor f1;
    f1.id = "f1";
    f1.ceilingHeight = 3.0;
    f1.slabThickness = 0.2;
    f1.stairs = {stair};
    Floor f2;
    f2.id = "f2";
    plan.floors = {f1, f2};
    return plan;
}

// A stair asset of the given kind and size, with its top step a little under its height.
StairAsset assetOf(double width = 1.0, double depth = 3.0, double height = 3.2, double top = 3.2)
{
    StairAsset a;
    a.id = "oak_stair";
    a.size = {width, depth, height};
    a.top = top;
    return a;
}

// A stair of a type at a spot, built from an asset.
Stair assetStair(const std::string& type, double x, double y, double rotation, StairTurn turn, StairAsset asset)
{
    Stair s;
    s.id = "s1";
    s.type = type;
    s.x = x;
    s.y = y;
    s.rotation = rotation;
    s.turn = turn;
    s.asset = std::move(asset);
    return s;
}

// The layout of a stair on the lower floor of a two floor plan.
StairLayout layoutOf(const Stair& stair)
{
    const Plan plan = twoFloorPlan(stair);
    return stairLayout(plan, plan.floors[0], stair);
}

// A project that holds the plan.
Project projectWith(const Plan& plan)
{
    Project p = makeNewProject();
    p.plan = plan;
    return p;
}

// The codes of the stair problems of the lower floor.
std::vector<std::string> problemCodes(const Plan& plan)
{
    std::vector<std::string> out;
    for (const StairProblem& p : stairProblems(plan, plan.floors[0])) out.push_back(p.code);
    return out;
}

// Says whether a polygon has a corner at a point.
bool hasCorner(const std::vector<Vec2>& polygon, Vec2 point)
{
    return std::any_of(polygon.begin(), polygon.end(), [&](const Vec2& p) { return distance(p, point) < 1e-9; });
}

// A stair's frame point (u, v) as a plan point.
Vec2 planPoint(const Stair& stair, double u, double v)
{
    const double r = stair.rotation * std::numbers::pi / 180.0;
    const Vec2 climb{-std::sin(r), std::cos(r)};
    const Vec2 right = rightOf(climb);
    return {stair.x + v * climb.x + u * right.x, stair.y + v * climb.y + u * right.y};
}

}

TEST_CASE("the frame of each kind of asset stair, turning left and right", "[core][stairs][stairassets]")
{
    const double w = 1.2;
    const double d = 3.0;
    for (const bool right : {true, false}) {
        const double s = right ? 1.0 : -1.0;
        const StairTurn turn = right ? StairTurn::Right : StairTurn::Left;
        INFO(std::string(right ? "right" : "left"));

        const StairAssetFrame straight = stairAssetFrame(assetStair("straight", 0, 0, 0, turn, assetOf(w, d)));
        CHECK(straight.footprint.size() == 4);
        CHECK(signedArea(straight.footprint) == Approx(w * d));
        CHECK(straight.walkLine == std::vector<Vec2>{{0.0, 0.0}, {0.0, d}});

        const StairAssetFrame spiral = stairAssetFrame(assetStair("spiral", 0, 0, 0, turn, assetOf(w, d)));
        CHECK(spiral == straight);

        const StairAssetFrame l = stairAssetFrame(assetStair("l_shape", 0, 0, 0, turn, assetOf(w, d)));
        CHECK(l.footprint.size() == 5);
        CHECK(std::fabs(signedArea(l.footprint)) == Approx(w * d));
        CHECK(hasCorner(l.footprint, {s * w / 2, d / 2}));
        REQUIRE(l.walkLine.size() == 3);
        CHECK(l.walkLine[0].x == Approx(-s * w / 4));
        CHECK(l.walkLine[0].y == Approx(0.0));
        CHECK(l.walkLine[1].x == Approx(-s * w / 4));
        CHECK(l.walkLine[1].y == Approx(3 * d / 4));
        CHECK(l.walkLine[2].x == Approx(s * w / 2));
        CHECK(l.walkLine[2].y == Approx(3 * d / 4));

        const StairAssetFrame u = stairAssetFrame(assetStair("u_shape", 0, 0, 0, turn, assetOf(w, d)));
        CHECK(u.footprint.size() == 5);
        CHECK(std::fabs(signedArea(u.footprint)) == Approx(w * d));
        CHECK(hasCorner(u.footprint, {0.0, 0.0}));
        REQUIRE(u.walkLine.size() == 4);
        CHECK(u.walkLine[1].y == Approx(3 * d / 4));
        CHECK(u.walkLine[2].x == Approx(s * w / 4));
        CHECK(u.walkLine[3].x == Approx(s * w / 4));
        CHECK(u.walkLine[3].y == Approx(0.0));
    }
    CHECK(stairAssetFrame(Stair{}).footprint.empty());
    CHECK_FALSE(isAssetStair(Stair{}));
    CHECK(isAssetStair(assetStair("straight", 0, 0, 0, StairTurn::Right, assetOf())));
}

TEST_CASE("an asset stair's layout is its box with the walk line and arrival of its kind", "[core][stairs][stairassets]")
{
    for (const std::string type : {"straight", "l_shape", "u_shape", "spiral"}) {
        for (const double rotation : {0.0, 90.0}) {
            for (const StairTurn turn : {StairTurn::Right, StairTurn::Left}) {
                INFO(type << " rotation " << rotation);
                const Stair stair = assetStair(type, 2.0, 1.0, rotation, turn, assetOf(1.2, 3.0));
                const StairLayout layout = layoutOf(stair);
                REQUIRE(layout.status.ok());
                CHECK(layout.steps.empty());
                CHECK(layout.rise == Approx(3.2));
                CHECK(layout.riserCount == 17);
                CHECK(signedArea(layout.footprint) == Approx(1.2 * 3.0));
                CHECK(layout.toFloor == "f2");

                const StairAssetFrame frame = stairAssetFrame(stair);
                REQUIRE(layout.walkLine.size() == frame.walkLine.size());
                double length = 0.0;
                for (std::size_t i = 0; i < frame.walkLine.size(); ++i) {
                    const Vec2 expected = planPoint(stair, frame.walkLine[i].x, frame.walkLine[i].y);
                    CHECK(layout.walkLine[i].x == Approx(expected.x).margin(1e-9));
                    CHECK(layout.walkLine[i].y == Approx(expected.y).margin(1e-9));
                    if (i > 0) length += distance(frame.walkLine[i - 1], frame.walkLine[i]);
                }
                CHECK(layout.arrival == layout.walkLine.back());
                CHECK(layout.length == Approx(length));
                for (const Vec2& corner : frame.footprint) {
                    const Vec2 expected = planPoint(stair, corner.x, corner.y);
                    CHECK(hasCorner(layout.footprint, expected));
                }
            }
        }
    }
}

TEST_CASE("an asset stair at rotation 0 and 90 lands on known plan points", "[core][stairs][stairassets]")
{
    // At rotation 0 the stair climbs toward +y and its right is toward -x.
    const StairLayout a = layoutOf(assetStair("straight", 2.0, 1.0, 0.0, StairTurn::Right, assetOf(1.0, 3.0)));
    CHECK(a.arrival.x == Approx(2.0));
    CHECK(a.arrival.y == Approx(4.0));
    CHECK(hasCorner(a.footprint, {1.5, 1.0}));
    CHECK(hasCorner(a.footprint, {2.5, 4.0}));

    // At rotation 90 it climbs toward -x.
    const StairLayout b = layoutOf(assetStair("straight", 2.0, 1.0, 90.0, StairTurn::Right, assetOf(1.0, 3.0)));
    CHECK(b.arrival.x == Approx(-1.0));
    CHECK(b.arrival.y == Approx(1.0));
    CHECK(hasCorner(b.footprint, {2.0, 0.5}));
    CHECK(hasCorner(b.footprint, {-1.0, 1.5}));
}

TEST_CASE("the asset goes at the middle of its box, turned back down the climb", "[core][stairs][stairassets]")
{
    const double pi = std::numbers::pi;
    {
        const Stair stair = assetStair("straight", 2.0, 1.0, 0.0, StairTurn::Right, assetOf(1.0, 3.0));
        const StairLayout layout = layoutOf(stair);
        const OpeningAssetBuild build = stairAssetBuild(stair, layout, -0.5);
        CHECK(build.asset == "oak_stair");
        CHECK(build.location.x == Approx(2.0));
        CHECK(build.location.y == Approx(-2.5));
        CHECK(build.location.z == Approx(-0.5));
        CHECK(build.rotationZ == Approx(-pi));
        CHECK(build.scale.x == Approx(1.0));
        CHECK(build.scale.y == Approx(1.0));
        CHECK(build.scale.z == Approx(1.0));
    }
    {
        const Stair stair = assetStair("straight", 2.0, 1.0, 90.0, StairTurn::Right, assetOf(1.0, 3.0));
        const StairLayout layout = layoutOf(stair);
        const OpeningAssetBuild build = stairAssetBuild(stair, layout, 0.0);
        CHECK(build.location.x == Approx(0.5));
        CHECK(build.location.y == Approx(-1.0));
        CHECK(build.rotationZ == Approx(-3.0 * pi / 2.0));
    }
    CHECK(stairAssetBuild(Stair{}, StairLayout{}, 0.0).asset.empty());
}

TEST_CASE("the asset is stretched up only within 10 percent", "[core][stairs][stairassets]")
{
    const double rise = 3.2;
    struct Case {
        double top;
        double stretch;
        double scale;
        bool warns;
    };
    // The top of the asset for a 5, 10 and 25 percent stretch, then one that is 20 percent too tall.
    const std::vector<Case> cases = {{rise / 1.05, 0.05, 1.05, false},
                                     {rise / 1.10, 0.10, 1.10, false},
                                     {rise / 1.25, 0.25, 1.10, true},
                                     {rise / 0.80, 0.20, 0.90, true},
                                     {rise, 0.0, 1.0, false}};
    for (const Case& c : cases) {
        INFO("top " << c.top);
        const Stair stair = assetStair("straight", 0, 0, 0, StairTurn::Right, assetOf(1.0, 3.0, 5.0, c.top));
        CHECK(stairAssetStretch(stair, rise) == Approx(c.stretch));
        CHECK(stairAssetScaleZ(stair, rise) == Approx(c.scale));
        const Plan plan = twoFloorPlan(stair);
        const auto codes = problemCodes(plan);
        CHECK((std::find(codes.begin(), codes.end(), "stair_asset_stretched") != codes.end()) == c.warns);
    }
    CHECK(stairAssetStretch(Stair{}, rise) == 0.0);
    CHECK(stairAssetScaleZ(Stair{}, rise) == 1.0);

    // At 25 percent the scale stops at 1.1, so the top step ends 0.384 m short of the floor above.
    const Stair tall = assetStair("straight", 0, 0, 0, StairTurn::Right, assetOf(1.0, 3.0, 5.0, rise / 1.25));
    const Plan plan = twoFloorPlan(tall);
    const std::vector<StairProblem> problems = stairProblems(plan, plan.floors[0]);
    const auto found = std::find_if(problems.begin(), problems.end(), [](const StairProblem& p) { return p.code == "stair_asset_stretched"; });
    REQUIRE(found != problems.end());
    CHECK_FALSE(found->error);
    CHECK(found->message.find("25 percent") != std::string::npos);
    CHECK(found->message.find("0.38 m short") != std::string::npos);

    // A taller asset rises past the floor above.
    const Stair high = assetStair("straight", 0, 0, 0, StairTurn::Right, assetOf(1.0, 3.0, 5.0, rise / 0.8));
    const Plan highPlan = twoFloorPlan(high);
    const std::vector<StairProblem> highProblems = stairProblems(highPlan, highPlan.floors[0]);
    const auto past = std::find_if(highProblems.begin(), highProblems.end(), [](const StairProblem& p) { return p.code == "stair_asset_stretched"; });
    REQUIRE(past != highProblems.end());
    CHECK(past->message.find("past") != std::string::npos);
}

TEST_CASE("walls an asset stair crosses are reported and never changed", "[core][stairs][stairassets]")
{
    Plan plan = twoFloorPlan(assetStair("straight", 5.0, 5.0, 0.0, StairTurn::Right, assetOf(1.0, 3.0)));
    Floor& f1 = plan.floors[0];
    f1.points = {{"p1", 3.0, 6.0, 0.0}, {"p2", 8.0, 6.0, 0.0}};
    Wall w;
    w.id = "w1";
    w.from = "p1";
    w.to = "p2";
    f1.walls = {w};
    const Plan before = plan;
    const auto codes = problemCodes(plan);
    CHECK(std::find(codes.begin(), codes.end(), "stair_overlaps_wall") != codes.end());
    CHECK(plan == before);
}

TEST_CASE("the hole and the guard follow a swap between Plynth's L shape and an L asset", "[core][stairs][stairassets]")
{
    Stair stair;
    stair.id = "s1";
    stair.type = "l_shape";
    stair.x = 5.0;
    stair.y = 5.0;
    stair.turn = StairTurn::Right;
    Project project = projectWith(twoFloorPlan(stair));

    const auto holeOf = [&project]() {
        const Plan& plan = project.plan;
        const StairLayout layout = stairLayout(plan, plan.floors[0], plan.floors[0].stairs[0]);
        REQUIRE(layout.status.ok());
        return stairBuild(layout, 0.0).hole.outline;
    };
    const auto guardOf = [&project]() {
        const Plan& plan = project.plan;
        std::vector<StairRailing> guards;
        for (StairRailing& r : stairRailings(plan, TrimSettings{}, floorElevations(plan))) {
            if (r.kind == "guard") guards.push_back(std::move(r));
        }
        return guards;
    };

    const auto plynthHole = holeOf();
    const std::size_t plynthGuardSweeps = guardOf().at(0).sweeps.size();

    SetStairAssetCommand toAsset("s1", assetOf(1.2, 2.4, 3.2, 3.2));
    REQUIRE(toAsset.apply(project).ok());
    const auto assetHole = holeOf();
    CHECK(assetHole != plynthHole);
    CHECK(std::fabs(signedArea(assetHole)) == Approx(1.2 * 2.4));
    const auto guards = guardOf();
    REQUIRE(guards.size() == 1);
    CHECK(guards[0].floor == "f2");

    // The guard is open on the edge piece the arrival lies on: no rail passes through the arrival point.
    const StairLayout layout = stairLayout(project.plan, project.plan.floors[0], project.plan.floors[0].stairs[0]);
    const Vec2 arrival = planToWorld(layout.arrival);
    for (const Sweep& s : guards[0].sweeps) {
        if (s.sections.size() != 2) continue;
        auto middleOf = [](const std::vector<Vec3>& section) {
            Vec3 c;
            for (const Vec3& p : section) {
                c.x += p.x;
                c.y += p.y;
            }
            c.x /= static_cast<double>(section.size());
            c.y /= static_cast<double>(section.size());
            return c;
        };
        const Vec3 a = middleOf(s.sections[0]);
        const Vec3 b = middleOf(s.sections[1]);
        if (std::fabs(a.x - b.x) < 1e-9 && std::fabs(a.y - b.y) < 1e-9) continue;
        const Vec2 mid{(a.x + b.x) / 2.0, (a.y + b.y) / 2.0};
        CHECK(distance(mid, arrival) > 0.2);
    }

    toAsset.undo(project);
    CHECK(holeOf() == plynthHole);
    CHECK(guardOf().at(0).sweeps.size() == plynthGuardSweeps);

    REQUIRE(toAsset.apply(project).ok());
    SetStairAssetCommand back("s1", std::nullopt);
    REQUIRE(back.apply(project).ok());
    CHECK(holeOf() == plynthHole);
    CHECK_FALSE(project.plan.floors[0].stairs[0].asset);
    back.undo(project);
    CHECK(project.plan.floors[0].stairs[0].asset);
}

TEST_CASE("swapping to another asset clears the look and the same asset keeps it", "[core][stairs][stairassets]")
{
    Project project = projectWith(twoFloorPlan(assetStair("straight", 5, 5, 0, StairTurn::Right, assetOf())));
    REQUIRE(SetStairSlotMaterialCommand("s1", "Wood", "oak_planks").apply(project).ok());
    REQUIRE(SetStairPartHiddenCommand("s1", "rail", true).apply(project).ok());
    const auto& asset = [&project]() -> const std::optional<StairAsset>& { return project.plan.floors[0].stairs[0].asset; };
    REQUIRE(asset()->materials.size() == 1);

    StairAsset same = assetOf(1.0, 3.5, 3.4, 3.3);
    SetStairAssetCommand renew("s1", same);
    REQUIRE(renew.apply(project).ok());
    CHECK(asset()->size.depth == Approx(3.5));
    CHECK(asset()->top == Approx(3.3));
    CHECK(asset()->materials.size() == 1);
    CHECK(asset()->hiddenParts == std::vector<std::string>{"rail"});
    renew.undo(project);
    CHECK(asset()->top == Approx(3.2));
    CHECK(asset()->materials.size() == 1);

    StairAsset other = assetOf();
    other.id = "steel_stair";
    SetStairAssetCommand swap("s1", other);
    REQUIRE(swap.apply(project).ok());
    CHECK(asset()->id == "steel_stair");
    CHECK(asset()->materials.empty());
    CHECK(asset()->hiddenParts.empty());
    swap.undo(project);
    CHECK(asset()->id == "oak_stair");
    CHECK(asset()->materials.size() == 1);
    CHECK(asset()->hiddenParts.size() == 1);
}

TEST_CASE("a ramp with an asset is refused everywhere", "[core][stairs][stairassets]")
{
    Stair ramp = assetStair("ramp", 0, 0, 0, StairTurn::Right, assetOf());
    const Status checked = checkStair(ramp);
    CHECK(checked.code == ErrorCode::InvalidValue);
    CHECK(checked.message == "A ramp cannot use a stair asset.");
    CHECK(checkPlan(twoFloorPlan(ramp)).code == ErrorCode::InvalidValue);
    CHECK_FALSE(layoutOf(ramp).status.ok());

    Stair plain;
    plain.id = "s1";
    plain.type = "ramp";
    plain.rise = 1.0;
    Project project = projectWith(twoFloorPlan(plain));
    SetStairAssetCommand put("s1", assetOf());
    const Status status = put.apply(project);
    CHECK(status.code == ErrorCode::InvalidValue);
    CHECK(status.message == "A ramp cannot use a stair asset.");
    CHECK_FALSE(project.plan.floors[0].stairs[0].asset);

    CHECK(AddStairCommand("f1", ramp).apply(project).code == ErrorCode::InvalidValue);
}

TEST_CASE("a stair asset is checked: top, size and look", "[core][stairs][stairassets]")
{
    const auto statusFor = [](StairAsset a) {
        return checkStair(assetStair("straight", 0, 0, 0, StairTurn::Right, std::move(a)));
    };
    CHECK(statusFor(assetOf()).ok());
    CHECK(statusFor(assetOf(1, 3, 3.2, 3.3)).code == ErrorCode::InvalidValue);
    CHECK(statusFor(assetOf(1, 3, 3.2, 0.0)).code == ErrorCode::InvalidValue);
    CHECK(statusFor(assetOf(1, 3, 3.2, std::nan(""))).code == ErrorCode::InvalidValue);
    CHECK(statusFor(assetOf(0.0, 3, 3.2, 1.0)).code == ErrorCode::InvalidValue);
    CHECK(statusFor(assetOf(1, -1, 3.2, 1.0)).code == ErrorCode::InvalidValue);
    CHECK(statusFor(assetOf(1, 3, 0.0, 0.5)).code == ErrorCode::InvalidValue);
    StairAsset badId = assetOf();
    badId.id = "bad id";
    CHECK(statusFor(badId).code == ErrorCode::InvalidValue);
    StairAsset unsorted = assetOf();
    unsorted.materials = {{"b", "oak_planks"}, {"a", "oak_planks"}};
    CHECK(statusFor(unsorted).code == ErrorCode::InvalidValue);
    StairAsset badPart = assetOf();
    badPart.hiddenParts = {"two words"};
    CHECK(statusFor(badPart).code == ErrorCode::InvalidValue);

    Plan plan = twoFloorPlan(assetStair("straight", 0, 0, 0, StairTurn::Right, assetOf(1, 3, 3.2, 3.3)));
    const Status s = checkPlan(plan);
    CHECK(s.code == ErrorCode::InvalidValue);
    CHECK(s.where == "/floors/0/stairs/0/asset/top");
}

TEST_CASE("the top step command sets, refuses and merges", "[core][stairs][stairassets]")
{
    Project project = projectWith(twoFloorPlan(assetStair("straight", 5, 5, 0, StairTurn::Right, assetOf())));
    const auto top = [&project]() { return project.plan.floors[0].stairs[0].asset->top; };

    SetStairAssetTopCommand set("s1", 3.0);
    REQUIRE(set.apply(project).ok());
    CHECK(top() == Approx(3.0));
    CHECK(set.changes() == Change::Stairs);
    CHECK(set.floorId() == "f1");
    set.undo(project);
    CHECK(top() == Approx(3.2));

    CHECK(SetStairAssetTopCommand("s1", 3.3).apply(project).code == ErrorCode::InvalidValue);
    CHECK(SetStairAssetTopCommand("s1", 0.0).apply(project).code == ErrorCode::InvalidValue);
    CHECK(SetStairAssetTopCommand("s1", std::nan("")).apply(project).code == ErrorCode::InvalidValue);
    CHECK(SetStairAssetTopCommand("nope", 3.0).apply(project).code == ErrorCode::NotFound);
    CHECK(top() == Approx(3.2));

    SetStairAssetTopCommand first("s1", 3.0, 7);
    SetStairAssetTopCommand second("s1", 2.9, 7);
    SetStairAssetTopCommand other("s1", 2.8, 8);
    REQUIRE(first.apply(project).ok());
    CHECK(first.mergeWith(second));
    CHECK_FALSE(first.mergeWith(other));
    CHECK_FALSE(SetStairAssetTopCommand("s1", 3.0, 0).mergeWith(SetStairAssetTopCommand("s1", 2.0, 0)));

    Stair plain;
    plain.id = "s2";
    project.plan.floors[0].stairs.push_back(plain);
    const Status none = SetStairAssetTopCommand("s2", 1.0).apply(project);
    CHECK(none.code == ErrorCode::InvalidValue);
    CHECK(none.message == "Stair s2 is not built from an asset.");
}

TEST_CASE("the look commands change one stair and undo", "[core][stairs][stairassets]")
{
    Project project = projectWith(twoFloorPlan(assetStair("straight", 5, 5, 0, StairTurn::Right, assetOf())));
    const auto asset = [&project]() -> const StairAsset& { return *project.plan.floors[0].stairs[0].asset; };

    SetStairSlotMaterialCommand wood("s1", "Wood", "oak_planks");
    SetStairSlotMaterialCommand metal("s1", "Metal", "brushed_steel");
    REQUIRE(wood.apply(project).ok());
    REQUIRE(metal.apply(project).ok());
    REQUIRE(asset().materials.size() == 2);
    CHECK(asset().materials[0].slot == "Metal");
    CHECK(wood.changes() == Change::Stairs);
    CHECK(wood.floorId() == "f1");

    SetStairSlotMaterialCommand again("s1", "Wood", "oak_planks");
    REQUIRE(again.apply(project).ok());
    CHECK(asset().materials.size() == 2);
    SetStairSlotMaterialCommand clear("s1", "Wood", std::nullopt);
    REQUIRE(clear.apply(project).ok());
    CHECK(asset().materials.size() == 1);
    clear.undo(project);
    CHECK(asset().materials.size() == 2);
    CHECK(SetStairSlotMaterialCommand("s1", "Wood", "bad name").apply(project).code == ErrorCode::InvalidValue);
    CHECK(asset().materials.size() == 2);

    SetStairPartHiddenCommand hide("s1", "rail", true);
    SetStairPartHiddenCommand hideB("s1", "a_post", true);
    REQUIRE(hide.apply(project).ok());
    REQUIRE(hideB.apply(project).ok());
    CHECK(asset().hiddenParts == std::vector<std::string>{"a_post", "rail"});
    SetStairPartHiddenCommand show("s1", "rail", false);
    REQUIRE(show.apply(project).ok());
    CHECK(asset().hiddenParts == std::vector<std::string>{"a_post"});
    show.undo(project);
    CHECK(asset().hiddenParts == std::vector<std::string>{"a_post", "rail"});

    ResetStairLookCommand reset("s1");
    REQUIRE(reset.apply(project).ok());
    CHECK(asset().materials.empty());
    CHECK(asset().hiddenParts.empty());
    reset.undo(project);
    CHECK(asset().materials.size() == 2);
    CHECK(asset().hiddenParts.size() == 2);

    project.plan.floors[0].stairs[0].asset.reset();
    CHECK(SetStairSlotMaterialCommand("s1", "Wood", "oak_planks").apply(project).code == ErrorCode::InvalidValue);
    CHECK(SetStairPartHiddenCommand("s1", "rail", true).apply(project).code == ErrorCode::InvalidValue);
    CHECK(ResetStairLookCommand("s1").apply(project).code == ErrorCode::InvalidValue);
    CHECK(SetStairSlotMaterialCommand("nope", "Wood", "oak_planks").apply(project).code == ErrorCode::NotFound);
    CHECK(SetStairPartHiddenCommand("nope", "rail", true).apply(project).code == ErrorCode::NotFound);
    CHECK(ResetStairLookCommand("nope").apply(project).code == ErrorCode::NotFound);
}

TEST_CASE("SetStairCommand replaces the asset with the other values", "[core][stairs][stairassets]")
{
    Project project = projectWith(twoFloorPlan(assetStair("straight", 5, 5, 0, StairTurn::Right, assetOf())));
    Stair values = project.plan.floors[0].stairs[0];
    values.asset.reset();
    values.width = 1.4;
    SetStairCommand set("s1", values);
    REQUIRE(set.apply(project).ok());
    CHECK_FALSE(project.plan.floors[0].stairs[0].asset);
    set.undo(project);
    CHECK(project.plan.floors[0].stairs[0].asset);
}

TEST_CASE("the top step is guessed from the supports", "[core][stairs][stairassets]")
{
    AssetInfo info;
    info.id = "oak_stair";
    info.size = {1.2, 3.0, 3.1};

    CHECK(guessStairAssetTop(info) == Approx(3.1));
    info.supports = std::vector<AssetSupport>{};
    CHECK(guessStairAssetTop(info) == Approx(3.1));
    info.supports = std::vector<AssetSupport>{{-0.5, -1.0, 0.5, 0.0, 0.4, 2.0},
                                              {-0.5, 0.5, 0.5, 1.5, 1.2, 1.5},
                                              {-0.5, 1.0, 0.5, 1.5, 2.95, 0.5},
                                              {-0.5, 1.4, 0.5, 1.5, 1.8, 1.0}};
    CHECK(guessStairAssetTop(info) == Approx(2.95));
    info.supports = std::vector<AssetSupport>{{-0.5, -1.0, 0.5, 0.0, 0.4, 2.0}, {-0.5, 0.5, 0.5, 1.5, 1.2, 1.5}};
    CHECK(guessStairAssetTop(info) == Approx(3.1));

    info.supports = std::vector<AssetSupport>{{-0.5, 1.0, 0.5, 1.5, 2.95, 0.5}};
    const StairAssetPick pick = stairAssetFor(info);
    REQUIRE(pick.status.ok());
    CHECK(pick.asset.id == "oak_stair");
    CHECK(pick.asset.size == ItemSize{1.2, 3.0, 3.1});
    CHECK(pick.asset.top == Approx(2.95));
    CHECK(pick.asset.materials.empty());
    CHECK(pick.asset.hiddenParts.empty());

    info.size.depth = 0.0;
    const StairAssetPick unmeasured = stairAssetFor(info);
    CHECK(unmeasured.status.code == ErrorCode::InvalidValue);
    CHECK(unmeasured.status.message == "The asset oak_stair has no size yet. Refresh it in the Assets window first.");
}

TEST_CASE("the catalog problems of an asset stair", "[core][stairs][stairassets]")
{
    AssetInfo info;
    info.id = "oak_stair";
    info.size = {1.0, 3.0, 3.2};
    info.materials = {"Wood"};
    info.parts = std::vector<AssetPart>{{"rail", {"Wood"}, 10}};

    StairAsset own = assetOf();
    own.materials = {{"Wood", "oak_planks"}};
    own.hiddenParts = {"rail"};
    Stair stair = assetStair("straight", 5, 5, 0, StairTurn::Right, own);
    const Floor floor = twoFloorPlan(stair).floors[0];

    CHECK(stairAssetProblems(floor, stair, info).empty());

    info.size.depth = 3.0005;
    CHECK(stairAssetProblems(floor, stair, info).empty());
    info.size.depth = 3.5;
    auto problems = stairAssetProblems(floor, stair, info);
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].code == "stair_asset_resized");
    CHECK(problems[0].severity == BuildSeverity::Warning);
    CHECK(problems[0].floor == "f1");
    CHECK(problems[0].object == "s1");
    CHECK(problems[0].step == kCheckStep);
    CHECK(problems[0].message.find("Put the asset on stair s1 again to take its new size.") != std::string::npos);

    info.size.depth = 3.0;
    info.materials = {"Steel"};
    info.parts = std::vector<AssetPart>{{"post", {"Steel"}, 10}};
    problems = stairAssetProblems(floor, stair, info);
    REQUIRE(problems.size() == 2);
    CHECK(problems[0].code == "stair_slot_missing");
    CHECK(problems[1].code == "stair_part_missing");

    info.parts.reset();
    problems = stairAssetProblems(floor, stair, info);
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].code == "stair_slot_missing");

    CHECK(stairAssetProblems(floor, Stair{}, info).empty());
}

TEST_CASE("an asset stair round trips through the plan file and matches the schema", "[core][json][stairassets]")
{
    Plan plan = twoFloorPlan(assetStair("l_shape", 5, 5, 90.0, StairTurn::Left, assetOf(1.6, 2.4, 3.1, 3.05)));
    plan.floors[0].stairs[0].asset->materials = {{"Wood", "oak_planks"}};
    plan.floors[0].stairs[0].asset->hiddenParts = {"rail"};
    Stair plain;
    plain.id = "s2";
    plain.x = 1.0;
    plain.y = 1.0;
    plan.floors[0].stairs.push_back(plain);
    requirePlanValid(plan);

    const Json json = planToJson(plan);
    CHECK(json["floors"][0]["stairs"][0]["asset"]["id"] == "oak_stair");
    CHECK(json["floors"][0]["stairs"][0]["asset"]["size"]["depth"] == 2.4);
    CHECK(json["floors"][0]["stairs"][0]["asset"]["top"] == 3.05);
    CHECK(json["floors"][0]["stairs"][0]["asset"]["materials"][0]["slot"] == "Wood");
    CHECK(json["floors"][0]["stairs"][0]["asset"]["hidden_parts"][0] == "rail");
    CHECK(json["floors"][0]["stairs"][1]["asset"].is_null());
    CHECK(schemaProblem("plan.schema.json", nlohmann::json::parse(json.dump())) == "");

    const PlanRead read = planFromJson(json);
    requireOk(read.status);
    CHECK(read.plan == plan);
    CHECK(planToJson(read.plan) == json);

    Json noMaterials = json;
    noMaterials["floors"][0]["stairs"][0]["asset"].erase("materials");
    noMaterials["floors"][0]["stairs"][0]["asset"].erase("hidden_parts");
    const PlanRead bare = planFromJson(noMaterials);
    requireOk(bare.status);
    CHECK(bare.plan.floors[0].stairs[0].asset->materials.empty());

    Json unknownField = json;
    unknownField["floors"][0]["stairs"][0]["asset"]["extra"] = 1;
    CHECK(planFromJson(unknownField).status.code == ErrorCode::BadFile);
    Json noTop = json;
    noTop["floors"][0]["stairs"][0]["asset"].erase("top");
    CHECK(planFromJson(noTop).status.code == ErrorCode::BadFile);

    Json ramp = json;
    ramp["floors"][0]["stairs"][0]["type"] = "ramp";
    CHECK(schemaProblem("plan.schema.json", nlohmann::json::parse(ramp.dump())) != "");
}

TEST_CASE("a version 8 plan opens with asset null on every stair", "[core][json][stairassets][migrate]")
{
    Plan plan = twoFloorPlan(assetStair("straight", 5, 5, 0, StairTurn::Right, assetOf()));
    Json json = planToJson(plan);
    planBackTo8(json);
    CHECK(json["floors"][0]["stairs"][0].contains("asset") == false);
    CHECK(schemaProblem("plan.v8.schema.json", nlohmann::json::parse(json.dump())) == "");
    const PlanRead read = planFromJson(json);
    requireOk(read.status);
    CHECK(read.migrated);
    CHECK(read.fileVersion == 8);
    CHECK_FALSE(read.plan.floors[0].stairs[0].asset);
    CHECK(planToJson(read.plan)["floors"][0]["stairs"][0]["asset"].is_null());
}

TEST_CASE("the saved version 9 file with an asset stair opens and writes back the same", "[core][json][stairassets]")
{
    const std::string text = readTextFile(std::filesystem::path(PLYNTH_FORMATS_DIR) / "plan.v9.json");
    REQUIRE_FALSE(text.empty());
    CHECK(schemaProblem("plan.v9.schema.json", nlohmann::json::parse(text)) == "");
    const PlanRead read = planFromJson(Json::parse(text));
    requireOk(read.status);
    CHECK(read.fileVersion == 9);
    CHECK(read.migrated);
    const Floor& ground = read.plan.floors[0];
    REQUIRE(ground.stairs.size() == 2);
    CHECK_FALSE(ground.stairs[0].asset);
    REQUIRE(ground.stairs[1].asset);
    const StairAsset& asset = *ground.stairs[1].asset;
    CHECK(asset.id == "oak_stair_l");
    CHECK(asset.size == ItemSize{1.6, 2.4, 3.1});
    CHECK(asset.top == Approx(3.05));
    REQUIRE(asset.materials.size() == 1);
    CHECK(asset.materials[0].material == "oak_planks");
    CHECK(asset.hiddenParts == std::vector<std::string>{"stair_rail"});
    requireOk(checkPlan(read.plan));
    Json expected = Json::parse(text);
    expected["version"] = kPlanFormatVersion;
    for (Json& floor : expected["floors"])
        if (floor.contains("rooms"))
            for (Json& room : floor["rooms"]) room.erase("dressing");
    CHECK(planToJson(read.plan) == expected);
}

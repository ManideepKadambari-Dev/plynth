#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/CurtainWalls.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/commands/OpeningCommands.h>
#include <plynth/core/commands/WallCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// The square with the room r1 inside its walls.
Project squareWithRoom()
{
    Project p = test::squareProjectWithWalls();
    Room room;
    room.id = "r1";
    room.walls = {"w1", "w2", "w3", "w4"};
    p.plan.floors[0].rooms.push_back(room);
    return p;
}

// Makes a wall of the first floor a curtain wall with a grid, by the command.
void makeCurtain(Project& p, const Id& wall, std::optional<CurtainGrid> grid = std::nullopt)
{
    SetWallKindCommand set(wall, WallKind::Curtain, std::nullopt, std::move(grid));
    test::requireOk(set.apply(p));
}

// The part of the first floor with an id and a kind. Null when there is none.
const BuildPart* partOf(const BuildPlan& plan, const Id& id, const std::string& kind)
{
    for (const BuildPart& part : plan.floorParts.at(0)) {
        if (part.id == id && part.kind == kind) return &part;
    }
    return nullptr;
}

// Whether the build plan lists a problem with this code about an object.
bool hasProblem(const BuildPlan& plan, const std::string& code, const Id& object)
{
    return std::any_of(plan.problems.begin(), plan.problems.end(),
                       [&](const BuildProblem& p) { return p.code == code && p.object == object; });
}

// The prisms of a part whose slot starts with a name.
std::vector<PartPrism> prismsIn(const BuildPart& part, const std::string& slot)
{
    std::vector<PartPrism> out;
    for (const PartPrism& prism : part.prisms) {
        if (prism.slot.rfind(slot, 0) == 0) out.push_back(prism);
    }
    return out;
}

// Whether a cell lies inside the span of a break, below its head.
bool cellInBreak(const CurtainCell& cell, const CurtainBreak& b)
{
    return cell.u0 > b.u0 - 1e-6 && cell.u1 < b.u1 + 1e-6 && cell.v0 < b.v1 - 1e-6 && cell.v1 > b.v0 + 1e-6;
}

}

TEST_CASE("a curtain grid is checked", "[core][curtain]")
{
    CHECK(checkCurtainGrid(CurtainGrid{}, "").ok());
    CurtainGrid g;
    g.mullionSpacing = 0.2;
    CHECK(checkCurtainGrid(g, "/curtain").code == ErrorCode::InvalidValue);
    CHECK(checkCurtainGrid(g, "/curtain").where == "/curtain/mullion_spacing");
    g = CurtainGrid{};
    g.transomSpacing = 0.1;
    CHECK_FALSE(checkCurtainGrid(g, "").ok());
    g.transomSpacing = 1.2;
    CHECK(checkCurtainGrid(g, "").ok());
    g = CurtainGrid{};
    g.mullionWidth = 0.8;
    CHECK_FALSE(checkCurtainGrid(g, "").ok());
    g = CurtainGrid{};
    g.mullionSpacing = 0.4;
    g.mullionWidth = 0.25;
    CHECK_FALSE(checkCurtainGrid(g, "").ok());
    g = CurtainGrid{};
    g.mullionDepth = 0.0;
    CHECK_FALSE(checkCurtainGrid(g, "").ok());
    g = CurtainGrid{};
    g.glassMaterial = "no good";
    CHECK_FALSE(checkCurtainGrid(g, "").ok());
}

TEST_CASE("a curtain grid on a wall that is not a curtain wall is refused by the plan check", "[core][curtain][plan]")
{
    Project p = test::squareProjectWithWalls();
    p.plan.floors[0].walls[0].curtain = CurtainGrid{};
    CHECK_FALSE(checkPlan(p.plan).ok());
    p.plan.floors[0].walls[0].kind = WallKind::Curtain;
    test::requireOk(checkPlan(p.plan));
}

TEST_CASE("the layout spreads mullions evenly inside the wall's ends", "[core][curtain]")
{
    const CurtainLayout layout = curtainLayout(CurtainGrid{}, 6.0, 3.0, {});
    REQUIRE(layout.mullions.size() == 5);
    CHECK(layout.mullions.front() == Approx(0.025));
    CHECK(layout.mullions.back() == Approx(5.975));
    CHECK(layout.mullions[2] == Approx(3.0));
    CHECK(layout.transoms.empty());
    REQUIRE(layout.cells.size() == 4);
    CHECK(layout.cells[0].u0 == Approx(0.05));
    CHECK(layout.cells[0].v0 == Approx(0.05));
    CHECK(layout.cells[0].v1 == Approx(2.95));

    CurtainGrid rows;
    rows.transomSpacing = 1.0;
    const CurtainLayout grid = curtainLayout(rows, 6.0, 3.0, {});
    CHECK(grid.transoms.size() == 8);
    CHECK(grid.cells.size() == 12);
    CHECK(grid.transoms[0].v == Approx(1.0));

    CHECK(curtainLayout(CurtainGrid{}, 0.08, 3.0, {}).mullions.empty());
    CHECK(curtainLayout(CurtainGrid{}, 4.0, 0.05, {}).cells.empty());
}

TEST_CASE("a door breaks the grid: jambs at its sides, a bar over it and no glass in it", "[core][curtain]")
{
    CurtainGrid grid;
    grid.transomSpacing = 1.0;
    const CurtainBreak door{2.55, 3.45, 0.0, 2.1};
    const CurtainLayout layout = curtainLayout(grid, 6.0, 3.0, {door});
    CHECK(std::count_if(layout.mullions.begin(), layout.mullions.end(), [](double u) { return std::abs(u - 2.525) < 1e-9; }) == 1);
    CHECK(std::count_if(layout.mullions.begin(), layout.mullions.end(), [](double u) { return std::abs(u - 3.475) < 1e-9; }) == 1);
    CHECK_FALSE(std::any_of(layout.mullions.begin(), layout.mullions.end(), [](double u) { return u > 2.5 && u < 3.5 && std::abs(u - 2.525) > 1e-9 && std::abs(u - 3.475) > 1e-9; }));
    for (const CurtainCell& cell : layout.cells) CHECK_FALSE(cellInBreak(cell, door));
    const auto over = std::find_if(layout.transoms.begin(), layout.transoms.end(),
                                   [](const CurtainBar& b) { return b.u0 == Approx(2.55) && b.v == Approx(2.125); });
    CHECK(over != layout.transoms.end());
    // The regular transoms do not cross the door.
    for (const CurtainBar& bar : layout.transoms) {
        if (bar.u0 > 2.5 && bar.u1 < 3.5) CHECK(bar.v == Approx(2.125));
    }
    const auto above = std::find_if(layout.cells.begin(), layout.cells.end(),
                                    [](const CurtainCell& c) { return c.u0 == Approx(2.55) && c.v0 == Approx(2.15); });
    REQUIRE(above != layout.cells.end());
    CHECK(above->v1 == Approx(2.95));
}

TEST_CASE("a window breaks the grid with a bar under and over it and glass round it", "[core][curtain]")
{
    const CurtainBreak window{1.0, 2.2, 0.9, 2.1};
    const CurtainLayout layout = curtainLayout(CurtainGrid{}, 6.0, 3.0, {window});
    for (const CurtainCell& cell : layout.cells) CHECK_FALSE(cellInBreak(cell, window));
    std::vector<double> bars;
    for (const CurtainBar& bar : layout.transoms) {
        if (bar.u0 == Approx(1.0)) bars.push_back(bar.v);
    }
    REQUIRE(bars.size() == 2);
    CHECK(bars[0] == Approx(0.875));
    CHECK(bars[1] == Approx(2.125));
    std::size_t inBay = 0;
    for (const CurtainCell& cell : layout.cells) {
        if (cell.u0 == Approx(1.0)) ++inBay;
    }
    CHECK(inBay == 2);
}

TEST_CASE("setting a wall to curtain stores its grid and undo puts the wall back", "[core][curtain][commands]")
{
    Project p = test::squareProjectWithWalls();
    const Plan before = p.plan;
    SetWallKindCommand set("w1", WallKind::Curtain);
    test::requireOk(set.apply(p));
    const Wall& wall = p.plan.floors[0].walls[0];
    CHECK(wall.kind == WallKind::Curtain);
    REQUIRE(wall.curtain.has_value());
    CHECK(*wall.curtain == CurtainGrid{});
    test::requirePlanValid(p.plan);
    set.undo(p);
    CHECK(p.plan == before);

    CurtainGrid grid;
    grid.mullionSpacing = 1.2;
    grid.frameMaterial = "steel";
    makeCurtain(p, "w1", grid);
    CHECK(p.plan.floors[0].walls[0].curtain->mullionSpacing == Approx(1.2));
    SetWallKindCommand back("w1", WallKind::Solid);
    test::requireOk(back.apply(p));
    CHECK_FALSE(p.plan.floors[0].walls[0].curtain.has_value());
    back.undo(p);
    CHECK(p.plan.floors[0].walls[0].curtain == grid);

    CHECK(SetWallKindCommand("w2", WallKind::Solid, std::nullopt, CurtainGrid{}).apply(p).code == ErrorCode::InvalidValue);
    CurtainGrid bad;
    bad.mullionSpacing = 10.0;
    CHECK(SetWallKindCommand("w2", WallKind::Curtain, std::nullopt, bad).apply(p).code == ErrorCode::InvalidValue);
    CHECK(SetWallKindCommand("w9", WallKind::Curtain).apply(p).code == ErrorCode::NotFound);
}

TEST_CASE("a curtain wall builds no wall solid but a curtain part with frame, glass and collision", "[core][curtain]")
{
    Project p = squareWithRoom();
    makeCurtain(p, "w1");
    const BuildPlan plan = makeBuildPlan(p, {});
    for (const WallSolid& solid : plan.floors[0].wallSolids) {
        for (const WallEdge& edge : solid.outline.edges) {
            if (edge.side) CHECK(edge.wall != "w1");
        }
    }
    const BuildPart* part = partOf(plan, "w1", "curtain_wall");
    REQUIRE(part != nullptr);
    CHECK(part->object == "f1_w1_Curtain");
    const Floor& floor = p.plan.floors[0];
    const double length = wallCurve(floor, floor.walls[0]).length;
    const double height = wallHeight(floor, floor.walls[0]);
    const CurtainLayout layout = curtainLayout(CurtainGrid{}, length, height, {});
    CHECK(prismsIn(*part, "Glass").size() == layout.cells.size());
    CHECK_FALSE(prismsIn(*part, "Frame").empty());
    CHECK_FALSE(part->collision.empty());
    for (const PartPrism& glass : prismsIn(*part, "Glass")) {
        CHECK(glass.bottom == Approx(0.05));
        CHECK(glass.top == Approx(height - 0.05));
    }
    for (const BuildProblem& problem : plan.problems) CHECK(problem.code != "curtain_wall_too_small");
}

TEST_CASE("the spandrel covers the slab edge on the face that looks into no room", "[core][curtain]")
{
    Project p = squareWithRoom();
    makeCurtain(p, "w1");
    const BuildPlan plan = makeBuildPlan(p, {});
    const SlabBuild& slab = plan.floors[0].slab;
    REQUIRE_FALSE(slab.polygons.empty());
    const BuildPart* part = partOf(plan, "w1", "curtain_wall");
    REQUIRE(part != nullptr);
    std::size_t spandrels = 0;
    for (const PartPrism& prism : part->prisms) {
        if (prism.bottom != Approx(slab.bottom) || prism.top != Approx(slab.top)) continue;
        ++spandrels;
        // w1 runs along the top of the plan, so outside is plan y below 0, world y above 0.
        for (const Vec2& point : prism.outline) CHECK(point.y > 0.09);
    }
    CHECK(spandrels == 1);
}

TEST_CASE("a door on a curtain wall is built in the grid without a cut", "[core][curtain]")
{
    Project p = squareWithRoom();
    AddOpeningCommand add(test::doorOn("w1", 2.0));
    test::requireOk(add.apply(p));
    const Id door = p.plan.floors[0].openings[0].id;
    makeCurtain(p, "w1");
    const BuildPlan plan = makeBuildPlan(p, {});
    REQUIRE(plan.floors[0].openings.size() == 1);
    const OpeningBuild& built = plan.floors[0].openings[0];
    CHECK(built.id == door);
    CHECK(built.uncut);
    CHECK(built.threshold.size() >= 3);
    CHECK_FALSE(hasProblem(plan, "opening_on_open_wall", door));
    CHECK_FALSE(hasProblem(plan, "opening_does_not_fit", door));

    const BuildPart* part = partOf(plan, "w1", "curtain_wall");
    REQUIRE(part != nullptr);
    // No glass stands in the doorway: every pane that reaches down to the sill is clear of the door's span.
    const Vec2 centre = built.centre;
    for (const PartPrism& glass : prismsIn(*part, "Glass")) {
        if (glass.bottom > 2.0) continue;
        for (const Vec2& point : glass.outline) CHECK(std::abs(point.x - centre.x) > 0.44);
    }

    test::TempDir tmp("curtain-job");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    CHECK(job["params"]["floors"][0]["openings"][0]["uncut"] == true);
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("an opening on an open wall is still left out", "[core][curtain][openwall]")
{
    Project p = test::squareProjectWithWalls();
    AddOpeningCommand add(test::doorOn("w1", 2.0));
    test::requireOk(add.apply(p));
    test::requireOk(SetWallKindCommand("w1", WallKind::Open).apply(p));
    const BuildPlan plan = makeBuildPlan(p, {});
    CHECK(plan.floors[0].openings.empty());
}

TEST_CASE("a curved curtain wall is followed piece by piece", "[core][curtain]")
{
    Project p = squareWithRoom();
    p.plan.floors[0].walls[0].bulge = -0.6;
    makeCurtain(p, "w1");
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partOf(plan, "w1", "curtain_wall");
    REQUIRE(part != nullptr);
    const Floor& floor = p.plan.floors[0];
    const WallCurve curve = wallCurve(floor, floor.walls[0]);
    const CurtainLayout layout = curtainLayout(CurtainGrid{}, curve.length, wallHeight(floor, floor.walls[0]), {});
    CHECK(prismsIn(*part, "Glass").size() > layout.cells.size());
}

TEST_CASE("a curtain wall too small for its mullions is reported and left out", "[core][curtain]")
{
    Project p = test::squareProjectWithWalls();
    p.plan.floors[0].walls[0].height = 0.08;
    makeCurtain(p, "w1");
    const BuildPlan plan = makeBuildPlan(p, {});
    CHECK(hasProblem(plan, "curtain_wall_too_small", "w1"));
    CHECK(partOf(plan, "w1", "curtain_wall") == nullptr);
}

TEST_CASE("a plan without curtain walls builds no curtain parts and writes no uncut opening", "[core][curtain]")
{
    Project p = squareWithRoom();
    AddOpeningCommand add(test::doorOn("w1", 2.0));
    test::requireOk(add.apply(p));
    const BuildPlan plan = makeBuildPlan(p, {});
    for (const BuildPart& part : plan.floorParts.at(0)) CHECK(part.kind != "curtain_wall");
    for (const OpeningBuild& opening : plan.floors[0].openings) CHECK_FALSE(opening.uncut);
    test::TempDir tmp("curtain-none-job");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    CHECK_FALSE(job["params"]["floors"][0]["openings"][0].contains("uncut"));
}

TEST_CASE("a curtain wall and its grid round trip through the plan file", "[core][curtain][json]")
{
    Project p = test::squareProjectWithWalls();
    CurtainGrid grid;
    grid.transomSpacing = 1.4;
    grid.glassMaterial = "glass";
    makeCurtain(p, "w2", grid);
    const Json json = planToJson(p.plan);
    CHECK(json["floors"][0]["walls"][1]["kind"] == "curtain");
    CHECK(json["floors"][0]["walls"][1]["curtain"]["transom_spacing"] == 1.4);
    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(read.plan == p.plan);
    Json bad = json;
    bad["floors"][0]["walls"][1]["curtain"]["mullion_spacing"] = 0.1;
    CHECK_FALSE(planFromJson(bad).status.ok());
}

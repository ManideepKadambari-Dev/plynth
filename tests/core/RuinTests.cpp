#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/Collision.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/Ruins.h>
#include <plynth/core/Storeys.h>
#include <plynth/core/commands/RuinCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// A floor holding a w by d rectangle of 0.2 m walls a1 to a4 round one room, with a door on a1 and a window on a3.
Floor rectangleFloor(const std::string& id, double w, double d)
{
    Floor f;
    f.id = id;
    f.name = id;
    f.points = {{id + "p1", 0.0, 0.0, 0.0}, {id + "p2", w, 0.0, 0.0}, {id + "p3", w, d, 0.0}, {id + "p4", 0.0, d, 0.0}};
    const std::string ends[4][2] = {{id + "p1", id + "p2"}, {id + "p2", id + "p3"}, {id + "p3", id + "p4"}, {id + "p4", id + "p1"}};
    Room room;
    room.id = id + "r1";
    for (int i = 0; i < 4; ++i) {
        Wall wall;
        wall.id = id + "a" + std::to_string(i + 1);
        wall.from = ends[i][0];
        wall.to = ends[i][1];
        wall.thickness = 0.2;
        f.walls.push_back(wall);
        room.walls.push_back(wall.id);
    }
    f.rooms = {room};
    Opening door = test::doorOn(id + "a1", w / 3.0);
    door.id = id + "o1";
    Opening window;
    window.id = id + "o2";
    window.wall = id + "a3";
    window.offset = w / 2.0;
    window.type = OpeningType::Window;
    window.width = 1.2;
    window.height = 1.2;
    window.sill = 0.9;
    f.openings = {door, window};
    return f;
}

// A one floor house, 10 by 8 metres, as a ruin with the given seed and amount and everything on.
Project ruinedHouse(int seed, double amount)
{
    Project p = makeNewProject();
    p.plan.floors[0] = rectangleFloor("f1", 10.0, 8.0);
    Ruin ruin;
    ruin.seed = seed;
    ruin.amount = amount;
    p.plan.ruin = ruin;
    return p;
}

// The same house with a second floor of the same size on top.
Project ruinedTwoFloors(int seed, double amount)
{
    Project p = ruinedHouse(seed, amount);
    p.plan.floors.push_back(rectangleFloor("f2", 10.0, 8.0));
    return p;
}

// The rubble part of a floor of a build plan. Null when there is none.
const BuildPart* rubbleOf(const BuildPlan& plan, std::size_t floor)
{
    for (const BuildPart& part : plan.floorParts.at(floor)) {
        if (part.kind == "rubble") return &part;
    }
    return nullptr;
}

// The number of roof faces of a floor that are rims or fascias.
std::size_t edgeFaces(const FloorBuild& floor)
{
    std::size_t count = 0;
    for (const RoofBuild& roof : floor.roofs) {
        for (const RoofFace& face : roof.faces) count += face.part == RoofPart::Edge ? 1 : 0;
    }
    return count;
}

// The volume of every wall collision piece of a floor.
double wallCollisionVolume(const std::vector<CollisionShape>& shapes)
{
    double total = 0.0;
    for (const CollisionShape& shape : shapes) {
        if (shape.kind != CollisionTargetKind::Walls) continue;
        for (const CollisionPiece& piece : shape.pieces) total += std::fabs(signedArea(piece.outline)) * (piece.top - piece.bottom);
    }
    return total;
}

// The area of a list of polygons, holes taken off.
double areaOf(const std::vector<WorldPolygon>& polygons)
{
    double total = 0.0;
    for (const WorldPolygon& p : polygons) {
        total += std::fabs(signedArea(p.outline));
        for (const std::vector<Vec2>& hole : p.holes) total -= std::fabs(signedArea(hole));
    }
    return total;
}

// The number of holes in a list of polygons.
std::size_t holeCount(const std::vector<WorldPolygon>& polygons)
{
    std::size_t count = 0;
    for (const WorldPolygon& p : polygons) count += p.holes.size();
    return count;
}

}

TEST_CASE("ruin values are checked", "[core][ruin]")
{
    Ruin ruin;
    CHECK(checkRuin(ruin, "/ruin").ok());
    ruin.amount = 0.05;
    CHECK(checkRuin(ruin, "/ruin").ok());
    ruin.amount = 1.0;
    CHECK(checkRuin(ruin, "/ruin").ok());
    ruin.amount = 0.0;
    const Status low = checkRuin(ruin, "/ruin");
    CHECK(low.code == ErrorCode::InvalidValue);
    CHECK(low.where == "/ruin/amount");
    ruin.amount = 1.5;
    CHECK_FALSE(checkRuin(ruin, "").ok());
    ruin.amount = std::numeric_limits<double>::quiet_NaN();
    CHECK_FALSE(checkRuin(ruin, "").ok());
}

TEST_CASE("a plan without a ruin loses nothing", "[core][ruin]")
{
    Project p = ruinedHouse(1, 0.8);
    p.plan.ruin.reset();
    const std::vector<double> levels = floorElevations(p.plan);
    CHECK(ruinFloor(p, 0, levels) == RuinFloor{});
    CHECK(withRuins(p) == p);
    const BuildPlan plan = makeBuildPlan(p, {});
    REQUIRE(plan.wallBreaks.size() == 1);
    CHECK(plan.wallBreaks[0].empty());
    CHECK(rubbleOf(plan, 0) == nullptr);
    for (const OpeningBuild& opening : plan.floors[0].openings) CHECK_FALSE(opening.ruined);
}

TEST_CASE("the same seed builds the same ruin", "[core][ruin]")
{
    const Project p = ruinedTwoFloors(7, 0.8);
    const std::vector<double> levels = floorElevations(p.plan);
    CHECK(ruinFloor(p, 0, levels) == ruinFloor(p, 0, levels));
    CHECK(ruinFloor(p, 1, levels) == ruinFloor(p, 1, levels));
    CHECK(makeBuildPlan(p, {}) == makeBuildPlan(p, {}));

    // Some other seed breaks the top floor another way.
    bool differs = false;
    const RuinFloor first = ruinFloor(p, 1, levels);
    for (int seed = 8; seed < 14 && !differs; ++seed) differs = ruinFloor(ruinedTwoFloors(seed, 0.8), 1, levels) != first;
    CHECK(differs);
}

TEST_CASE("a ruin breaks the wall tops, roof and slab of the top floor", "[core][ruin]")
{
    const Project p = ruinedHouse(3, 1.0);
    Project whole = p;
    whole.plan.ruin.reset();
    const std::vector<double> levels = floorElevations(p.plan);
    const RuinFloor ruin = ruinFloor(p, 0, levels);

    REQUIRE_FALSE(ruin.breaks.empty());
    for (const WallBreak& b : ruin.breaks) {
        CHECK(b.right.size() >= 3);
        CHECK(b.right.size() == b.left.size());
        CHECK(b.outline.size() == b.right.size());
        CHECK(b.thickness == Approx(0.2));
        for (std::size_t i = 0; i < b.right.size(); ++i) CHECK(b.right[i].z == Approx(b.left[i].z));
        // No break reaches below the stump every wall keeps.
        for (const Vec2& point : b.outline) CHECK(point.y >= 3.0 * 0.15 - 1e-9);
    }
    REQUIRE_FALSE(ruin.roofCuts.empty());
    CHECK(ruin.roofRims.size() == ruin.roofCuts.size());
    CHECK_FALSE(ruin.slabHoles.empty());
    CHECK_FALSE(ruin.gaps.empty());
    CHECK_FALSE(ruin.heaps.empty());
    // Amount 1 with glass on takes every door and window.
    CHECK(ruin.ruinedOpenings == std::vector<Id>{"f1o1", "f1o2"});

    const BuildPlan broken = makeBuildPlan(p, {});
    const BuildPlan intact = makeBuildPlan(whole, {});
    CHECK(broken.wallBreaks[0] == ruin.breaks);
    for (const OpeningBuild& opening : broken.floors[0].openings) CHECK(opening.ruined);
    CHECK(areaOf(broken.floors[0].slab.polygons) < areaOf(intact.floors[0].slab.polygons) - 0.1);
    CHECK(edgeFaces(broken.floors[0]) > edgeFaces(intact.floors[0]));
    REQUIRE(broken.floors[0].rooms.size() == 1);
    CHECK(areaOf(broken.floors[0].rooms[0].ceilingPolygons) < areaOf(intact.floors[0].rooms[0].ceilingPolygons) - 0.1);
    CHECK(areaOf(broken.floors[0].rooms[0].polygons) == Approx(areaOf(intact.floors[0].rooms[0].polygons)));
    CHECK(wallCollisionVolume(broken.collision[0]) < wallCollisionVolume(intact.collision[0]));
    const BuildPart* rubble = rubbleOf(broken, 0);
    REQUIRE(rubble != nullptr);
    CHECK(rubble->object == "f1_ruin_Rubble");
    CHECK(rubble->id == "ruin");
    CHECK_FALSE(rubble->faces.empty());
    CHECK(rubble->hulls.size() == ruin.heaps.size());
}

TEST_CASE("rims face into the roof hole and close the roof's thickness", "[core][ruin]")
{
    const Project p = ruinedHouse(5, 1.0);
    const std::vector<double> levels = floorElevations(p.plan);
    const RuinFloor ruin = ruinFloor(p, 0, levels);
    REQUIRE_FALSE(ruin.roofRims.empty());
    std::size_t faces = 0;
    for (const std::vector<RoofFace>& rims : ruin.roofRims) {
        for (const RoofFace& face : rims) {
            ++faces;
            REQUIRE(face.outline.size() == 4);
            CHECK(face.part == RoofPart::Edge);
            CHECK(face.outline[1].z > face.outline[0].z);
            CHECK(face.outline[2].z > face.outline[3].z);
        }
    }
    CHECK(faces > 0);
}

TEST_CASE("roofs off keeps every roof and slab and breaks only round openings", "[core][ruin]")
{
    for (int seed = 1; seed <= 6; ++seed) {
        Project p = ruinedTwoFloors(seed, 1.0);
        p.plan.ruin->roofs = false;
        p.plan.ruin->glass = false;
        const std::vector<double> levels = floorElevations(p.plan);
        for (std::size_t floor = 0; floor < 2; ++floor) {
            const RuinFloor ruin = ruinFloor(p, floor, levels);
            CHECK(ruin.roofCuts.empty());
            CHECK(ruin.slabHoles.empty());
            // Without glass only the openings a break reaches lose their fill, and every break is a round one.
            CHECK(ruin.ruinedOpenings.size() <= ruin.breaks.size());
            for (const WallBreak& b : ruin.breaks) {
                double top = -1e300;
                for (const Vec2& point : b.outline) top = std::max(top, point.y);
                CHECK(top < levels[floor] + 3.0 - 0.15);
            }
        }
    }
}

TEST_CASE("holes between floors cut the slab, the ceiling below and the floor above", "[core][ruin]")
{
    bool found = false;
    for (int seed = 1; seed <= 12 && !found; ++seed) {
        const Project p = ruinedTwoFloors(seed, 1.0);
        const std::vector<double> levels = floorElevations(p.plan);
        const RuinFloor lower = ruinFloor(p, 0, levels);
        if (lower.slabHoles.empty()) continue;
        found = true;
        // The lower floor stands wholly under the upper one, so it has no roof to break.
        CHECK(lower.roofCuts.empty());
        const BuildPlan plan = makeBuildPlan(p, {});
        CHECK(holeCount(plan.floors[0].slab.polygons) > 0);
        std::size_t ceilingHoles = 0;
        for (const RoomBuild& room : plan.floors[0].rooms) ceilingHoles += holeCount(room.ceilingPolygons);
        std::size_t floorHoles = 0;
        for (const RoomBuild& room : plan.floors[1].rooms) floorHoles += holeCount(room.polygons);
        CHECK(ceilingHoles > 0);
        CHECK(floorHoles > 0);
    }
    CHECK(found);
}

TEST_CASE("rubble can be left out and glass kept", "[core][ruin]")
{
    Project p = ruinedHouse(3, 1.0);
    p.plan.ruin->rubble = false;
    p.plan.ruin->glass = false;
    const std::vector<double> levels = floorElevations(p.plan);
    const RuinFloor ruin = ruinFloor(p, 0, levels);
    CHECK(ruin.heaps.empty());
    CHECK(rubbleOf(makeBuildPlan(p, {}), 0) == nullptr);
    for (const Id& id : ruin.ruinedOpenings) {
        // Only an opening a break reaches is ruined without glass.
        bool reached = false;
        const Opening* opening = findOpening(p.plan.floors[0], id);
        REQUIRE(opening != nullptr);
        for (const WallBreak& b : ruin.breaks) reached = reached || b.wall == opening->wall;
        CHECK(reached);
    }
}

TEST_CASE("the build job of a ruin fits the job schema", "[core][ruin][json]")
{
    const Project p = ruinedTwoFloors(4, 0.8);
    const BuildPlan plan = makeBuildPlan(p, {});
    test::TempDir tmp("ruin-job");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    bool anyBreaks = false;
    for (const Json& floor : job["params"]["floors"]) {
        if (!floor.contains("wall_breaks")) continue;
        anyBreaks = true;
        for (const Json& b : floor["wall_breaks"]) {
            CHECK(b["outline"].size() == b["right"].size());
            CHECK(b["thickness"].get<double>() == Approx(0.2));
        }
    }
    CHECK(anyBreaks);
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("a ruin cuts open the wall collision it reaches", "[core][ruin]")
{
    CollisionShape walls;
    walls.kind = CollisionTargetKind::Walls;
    walls.pieces.push_back({{{0.0, 0.0}, {1.0, 0.0}, {1.0, 1.0}, {0.0, 1.0}}, 0.0, 3.0});
    CollisionShape slab;
    slab.kind = CollisionTargetKind::Slab;
    slab.pieces.push_back({{{0.0, 0.0}, {1.0, 0.0}, {1.0, 1.0}, {0.0, 1.0}}, 3.0, 3.2});
    std::vector<CollisionShape> shapes{walls, slab};
    RuinGap gap;
    gap.area = {{0.4, -1.0}, {0.6, -1.0}, {0.6, 2.0}, {0.4, 2.0}};
    gap.bottom = 2.0;
    gap.top = 1000.0;
    cutRuinCollision(shapes, {gap});
    REQUIRE(shapes.size() == 2);
    CHECK(wallCollisionVolume(shapes) == Approx(0.8 * 3.0 + 0.2 * 2.0));
    for (const CollisionPiece& piece : shapes[0].pieces) CHECK(isConvexRing(piece.outline));
    CHECK(shapes[1].pieces.size() == 1);

    // A window gap keeps the wall above and below it.
    std::vector<CollisionShape> window{walls};
    gap.bottom = 1.0;
    gap.top = 2.0;
    cutRuinCollision(window, {gap});
    CHECK(wallCollisionVolume(window) == Approx(3.0 - 0.2));
}

TEST_CASE("trim through a broken part of a wall is left out", "[core][ruin]")
{
    TrimBuild cornice;
    cornice.kind = TrimKind::Cornice;
    Sweep through;
    through.sections = {{{0.0, 0.0, 2.4}, {0.0, 0.1, 2.4}}, {{1.0, 0.0, 2.4}, {1.0, 0.1, 2.4}}};
    Sweep clear;
    clear.sections = {{{5.0, 0.0, 2.4}, {5.0, 0.1, 2.4}}, {{6.0, 0.0, 2.4}, {6.0, 0.1, 2.4}}};
    cornice.sweeps = {through, clear};
    TrimBuild skirting;
    skirting.kind = TrimKind::Skirting;
    skirting.sweeps = {through};
    std::vector<TrimBuild> trim{cornice, skirting};

    RuinGap glassOnly;
    glassOnly.area = {{0.4, -1.0}, {0.6, -1.0}, {0.6, 2.0}, {0.4, 2.0}};
    glassOnly.bottom = 2.0;
    glassOnly.top = 3.0;
    glassOnly.trim = false;
    dropRuinedTrim(trim, {glassOnly});
    CHECK(trim.size() == 2);

    RuinGap broken = glassOnly;
    broken.area = {{-0.1, -1.0}, {0.6, -1.0}, {0.6, 2.0}, {-0.1, 2.0}};
    broken.trim = true;
    dropRuinedTrim(trim, {broken});
    REQUIRE(trim.size() == 1);
    CHECK(trim[0].kind == TrimKind::Cornice);
    CHECK(trim[0].sweeps.size() == 1);
}

TEST_CASE("SetRuinCommand sets, refuses, merges and undoes the ruin", "[core][ruin][command]")
{
    Project p = test::squareProjectWithWalls();
    Ruin ruin;
    ruin.seed = 9;
    ruin.amount = 0.3;
    SetRuinCommand set(ruin, 4);
    test::requireOk(set.apply(p));
    REQUIRE(p.plan.ruin);
    CHECK(p.plan.ruin->seed == 9);
    test::requireOk(checkPlan(p.plan));

    Ruin more = ruin;
    more.amount = 0.6;
    SetRuinCommand drag(more, 4);
    test::requireOk(drag.apply(p));
    CHECK(set.mergeWith(drag));
    set.undo(p);
    CHECK_FALSE(p.plan.ruin);

    Ruin bad = ruin;
    bad.amount = 2.0;
    SetRuinCommand refused(bad);
    CHECK(refused.apply(p).code == ErrorCode::InvalidValue);
    CHECK_FALSE(p.plan.ruin);

    Ruin broken = ruin;
    broken.rubbleAsset = PartAsset{};
    SetRuinCommand badAsset(broken);
    CHECK_FALSE(badAsset.apply(p).ok());
    CHECK_FALSE(p.plan.ruin);

    p.plan.ruin = ruin;
    SetRuinCommand clear(std::nullopt);
    test::requireOk(clear.apply(p));
    CHECK_FALSE(p.plan.ruin);
    CHECK(clear.name() == "Remove ruin");
    clear.undo(p);
    CHECK(p.plan.ruin == ruin);
    CHECK_FALSE(SetRuinCommand(ruin).mergeWith(SetRuinCommand(ruin)));
}

TEST_CASE("a ruin survives a save and a read", "[core][ruin][json]")
{
    Project p = ruinedHouse(-12, 0.35);
    p.plan.ruin->glass = false;
    const Json json = planToJson(p.plan);
    CHECK(json["ruin"]["seed"] == -12);
    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(read.plan.ruin == p.plan.ruin);
}

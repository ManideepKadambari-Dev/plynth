#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildGeometry.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/ExportGroups.h>
#include <plynth/core/FalseCeilings.h>
#include <plynth/core/FloorVoids.h>
#include <plynth/core/Geometry.h>
#include <plynth/core/PartAssets.h>
#include <plynth/core/Storeys.h>
#include <plynth/core/commands/FloorVoidCommands.h>
#include <plynth/core/commands/RemoveObjectCommands.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

using namespace plynth;

namespace {

// A floor holding a 6 by 6 square with 0.2 m walls and one room, its ids starting with the floor's.
Floor squareFloor(int n)
{
    const std::string f = "f" + std::to_string(n);
    Floor floor;
    floor.id = f;
    floor.name = "Floor " + std::to_string(n);
    floor.points = {{f + "p1", 0.0, 0.0, 0.0}, {f + "p2", 6.0, 0.0, 0.0}, {f + "p3", 6.0, 6.0, 0.0}, {f + "p4", 0.0, 6.0, 0.0}};
    Room room;
    room.id = f + "r1";
    for (int i = 0; i < 4; ++i) {
        Wall w;
        w.id = f + "w" + std::to_string(i + 1);
        w.from = f + "p" + std::to_string(i + 1);
        w.to = f + "p" + std::to_string((i + 1) % 4 + 1);
        w.thickness = 0.2;
        floor.walls.push_back(w);
        room.walls.push_back(w.id);
    }
    floor.rooms.push_back(room);
    return floor;
}

// A project of count floors, each the 6 by 6 square with its room.
Project tower(int count)
{
    Project p = test::squareProjectWithWalls();
    p.plan.floors.clear();
    for (int n = 1; n <= count; ++n) p.plan.floors.push_back(squareFloor(n));
    test::requireOk(checkPlan(p.plan));
    return p;
}

// A rectangle on the plan.
std::vector<PlanXY> rectangle(double x0, double y0, double x1, double y1)
{
    return {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
}

// Adds a void by its command and gives its id.
Id addVoid(Project& p, const Id& floor, const FloorVoid& v)
{
    AddFloorVoidCommand add(floor, v);
    test::requireOk(add.apply(p));
    return add.newFloorVoidId();
}

// A void of the given outline with the default rail.
FloorVoid voidOf(std::vector<PlanXY> outline, std::optional<Id> toFloor = std::nullopt)
{
    FloorVoid v;
    v.outline = std::move(outline);
    v.toFloor = std::move(toFloor);
    return v;
}

// The void rail parts of one void a floor got.
std::vector<const BuildPart*> partsOf(const BuildPlan& plan, std::size_t floor, const Id& id)
{
    std::vector<const BuildPart*> out;
    for (const BuildPart& part : plan.floorParts.at(floor)) {
        if (part.id == id && part.kind == "void_railing") out.push_back(&part);
    }
    return out;
}

// Whether the build plan lists a problem with this code about an object.
bool planHas(const BuildPlan& plan, const std::string& code, const Id& object)
{
    return std::any_of(plan.problems.begin(), plan.problems.end(),
                       [&](const BuildProblem& p) { return p.code == code && p.object == object; });
}

// The hole count of every polygon of a list, added up.
std::size_t holeCount(const std::vector<WorldPolygon>& polygons)
{
    std::size_t n = 0;
    for (const WorldPolygon& p : polygons) n += p.holes.size();
    return n;
}

// The placements of one part and role on a floor.
std::vector<PartAssetPlacement> placementsOf(const BuildPlan& plan, std::size_t floor, const Id& id, const std::string& role)
{
    std::vector<PartAssetPlacement> out;
    if (floor >= plan.partAssets.size()) return out;
    for (const PartAssetPlacement& p : plan.partAssets[floor]) {
        if (p.part == id && p.role == role) out.push_back(p);
    }
    return out;
}

// A library with a rail post and a rail panel sized for the rails here, and one far too big for either.
BuildAssetSource railLibrary()
{
    return [](std::string_view id) -> std::optional<BuildAssetState> {
        const std::filesystem::path path = "C:/library/items/kit/asset.blend";
        const auto sized = [&](double w, double d, double h) { return BuildAssetState{path, false, "", {}, ItemSize{w, d, h}}; };
        if (id == "rail_post") return sized(0.08, 0.08, 1.0);
        if (id == "rail_panel") return sized(1.0, 0.02, 1.0);
        if (id == "huge_kit") return sized(20.0, 20.0, 20.0);
        return std::nullopt;
    };
}

// A part asset naming a catalog id.
PartAsset kit(const std::string& id)
{
    PartAsset a;
    a.id = id;
    a.size = {1.0, 1.0, 1.0};
    return a;
}

// Whether any export group lists the void rails.
bool groupsListRails(const Project& p)
{
    for (const ExportGroup& g : automaticExportGroups(p)) {
        for (const ExportMember& m : g.members) {
            if (m.kind == "void_railing") return true;
        }
    }
    return false;
}

}

TEST_CASE("a plan without voids cuts no void holes", "[core][void][contract433]")
{
    const Project p = test::squareProjectWithWalls();
    CHECK(floorVoidHoles(p.plan, 0, floorElevations(p.plan)) == FloorVoidHoles{});
    FloorVoid square;
    square.outline = {{1.0, 1.0}, {3.0, 1.0}, {3.0, 3.0}, {1.0, 3.0}};
    CHECK(checkFloorVoidValues(square, "").ok());
    CHECK_FALSE(checkFloorVoidValues(FloorVoid{}, "").ok());
}

TEST_CASE("a plan without voids builds what it built before", "[core][void][build]")
{
    Project p = tower(2);
    const BuildPlan before = makeBuildPlan(p, {});
    const std::vector<double> levels = floorElevations(p.plan);
    for (std::size_t i = 0; i < p.plan.floors.size(); ++i) {
        CHECK(floorVoidHoles(p.plan, i, levels) == FloorVoidHoles{});
        CHECK(slabBuild(p.plan, i, levels) == slabBuild(p.plan, i, levels, {}));
        for (const BuildPart& part : before.floorParts.at(i)) CHECK(part.kind != "void_railing");
    }
    CHECK_FALSE(groupsListRails(p));

    // A void that is left out (on the lowest floor) changes no floor, slab or part.
    FloorVoid low = voidOf(rectangle(1.0, 1.0, 3.0, 3.0));
    low.id = "vd1";
    low.railing = false;
    p.plan.floors[0].voids.push_back(low);
    const BuildPlan after = makeBuildPlan(p, {});
    CHECK(after.floors == before.floors);
    CHECK(after.floorParts == before.floorParts);
    CHECK(planHas(after, "void_on_lowest_floor", "vd1"));
    CHECK_FALSE(groupsListRails(p));

    test::TempDir tmp("void-none");
    const Json a = makeBuildJob(p, after, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    p.plan.floors[0].voids.clear();
    const Json b = makeBuildJob(p, before, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    CHECK(a["params"]["floors"] == b["params"]["floors"]);
}

TEST_CASE("a double height living room opens the floor above, the ceiling and slab below, with a rail", "[core][void][build]")
{
    Project p = tower(2);
    const Id id = addVoid(p, "f2", voidOf(rectangle(1.5, 1.5, 4.5, 4.5)));
    const std::vector<double> levels = floorElevations(p.plan);

    const FloorVoidHoles below = floorVoidHoles(p.plan, 0, levels);
    CHECK(below.floorHoles.empty());
    REQUIRE(below.ceilingHoles.size() == 1);
    CHECK(below.slabHoles.size() == 1);
    const FloorVoidHoles above = floorVoidHoles(p.plan, 1, levels);
    CHECK(above.floorHoles.size() == 1);
    CHECK(above.ceilingHoles.empty());
    CHECK(above.slabHoles.empty());
    CHECK(signedArea(below.ceilingHoles[0].outline) > 0.0);

    const BuildPlan plan = makeBuildPlan(p, {});
    REQUIRE(plan.floors.size() == 2);
    const RoomBuild& lower = plan.floors[0].rooms.at(0);
    const RoomBuild& upper = plan.floors[1].rooms.at(0);
    CHECK(holeCount(lower.polygons) == 0);
    CHECK(holeCount(lower.ceilingPolygons) == 1);
    CHECK(holeCount(upper.polygons) == 1);
    CHECK(holeCount(upper.ceilingPolygons) == 0);

    const SlabBuild& slab = plan.floors[0].slab;
    REQUIRE(slab.polygons.size() == 1);
    REQUIRE(slab.polygons[0].holes.size() == 1);
    for (const SlabSide side : slab.sides.at(0).holes.at(0)) CHECK(side == SlabSide::Well);
    CHECK(holeCount(plan.floors[1].slab.polygons) == 0);

    CHECK(partsOf(plan, 0, id).empty());
    const std::vector<const BuildPart*> rails = partsOf(plan, 1, id);
    REQUIRE(rails.size() == 1);
    const BuildPart& rail = *rails[0];
    CHECK(rail.object == "f2_" + id + "_VoidRailing");
    CHECK_FALSE(rail.prisms.empty());
    CHECK(rail.collision.size() == 4);
    for (const PartPrism& prism : rail.prisms) {
        CHECK(prism.bottom >= levels[1] - 1e-9);
        for (const Vec2& w : prism.outline) {
            const Vec2 q = worldToPlan(w);
            CHECK_FALSE((q.x > 1.5 + 1e-6 && q.x < 4.5 - 1e-6 && q.y > 1.5 + 1e-6 && q.y < 4.5 - 1e-6));
        }
    }
    CHECK(groupsListRails(p));
    CHECK(std::none_of(plan.problems.begin(), plan.problems.end(), [&](const BuildProblem& b) { return b.object == id; }));

    test::TempDir tmp("void-living");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("a three floor atrium opens every floor it runs through and has a rail on each", "[core][void][build]")
{
    Project p = tower(3);
    const Id id = addVoid(p, "f2", voidOf(rectangle(2.0, 2.0, 4.0, 4.0), "f3"));
    const std::vector<double> levels = floorElevations(p.plan);

    const FloorVoidHoles h0 = floorVoidHoles(p.plan, 0, levels);
    const FloorVoidHoles h1 = floorVoidHoles(p.plan, 1, levels);
    const FloorVoidHoles h2 = floorVoidHoles(p.plan, 2, levels);
    CHECK(h0.floorHoles.empty());
    CHECK(h0.ceilingHoles.size() == 1);
    CHECK(h0.slabHoles.size() == 1);
    CHECK(h1.floorHoles.size() == 1);
    CHECK(h1.ceilingHoles.size() == 1);
    CHECK(h1.slabHoles.size() == 1);
    CHECK(h2.floorHoles.size() == 1);
    CHECK(h2.ceilingHoles.empty());
    CHECK(h2.slabHoles.empty());

    const BuildPlan plan = makeBuildPlan(p, {});
    CHECK(holeCount(plan.floors[0].slab.polygons) == 1);
    CHECK(holeCount(plan.floors[1].slab.polygons) == 1);
    CHECK(holeCount(plan.floors[2].slab.polygons) == 0);
    CHECK(holeCount(plan.floors[1].rooms.at(0).polygons) == 1);
    CHECK(holeCount(plan.floors[1].rooms.at(0).ceilingPolygons) == 1);
    CHECK(holeCount(plan.floors[2].rooms.at(0).polygons) == 1);
    CHECK(holeCount(plan.floors[2].rooms.at(0).ceilingPolygons) == 0);
    CHECK(partsOf(plan, 0, id).empty());
    REQUIRE(partsOf(plan, 1, id).size() == 1);
    REQUIRE(partsOf(plan, 2, id).size() == 1);
    CHECK(partsOf(plan, 2, id)[0]->object == "f3_" + id + "_VoidRailing");
    for (const PartPrism& prism : partsOf(plan, 2, id)[0]->prisms) CHECK(prism.bottom >= levels[2] - 1e-9);
}

TEST_CASE("a void rail stands on the free edges only, never along a wall", "[core][void][build]")
{
    Project p = tower(2);
    // The west edge lies on the inner face of the west wall.
    const Id id = addVoid(p, "f2", voidOf(rectangle(0.1, 1.0, 3.0, 4.0)));
    const BuildPlan plan = makeBuildPlan(p, {});
    const std::vector<const BuildPart*> rails = partsOf(plan, 1, id);
    REQUIRE(rails.size() == 1);
    CHECK(rails[0]->collision.size() == 3);
    for (const PartPrism& prism : rails[0]->prisms) {
        for (const Vec2& w : prism.outline) CHECK(worldToPlan(w).x > 0.05);
    }

    FloorVoid none = p.plan.floors[1].voids[0];
    none.railing = false;
    SetFloorVoidCommand set(id, none);
    test::requireOk(set.apply(p));
    CHECK(partsOf(makeBuildPlan(p, {}), 1, id).empty());
    CHECK_FALSE(groupsListRails(p));
}

TEST_CASE("overlapping voids cut one hole", "[core][void][build]")
{
    Project p = tower(2);
    addVoid(p, "f2", voidOf(rectangle(1.0, 1.0, 3.0, 3.0)));
    addVoid(p, "f2", voidOf(rectangle(2.0, 2.0, 4.0, 4.0)));
    const BuildPlan plan = makeBuildPlan(p, {});
    CHECK(holeCount(plan.floors[0].slab.polygons) == 1);
    CHECK(holeCount(plan.floors[0].rooms.at(0).ceilingPolygons) == 1);
    CHECK(holeCount(plan.floors[1].rooms.at(0).polygons) == 1);
}

TEST_CASE("the void commands refuse a void that cannot be built", "[core][void][commands]")
{
    Project p = tower(3);
    const Floor& f1 = p.plan.floors[0];
    const Floor& f2 = p.plan.floors[1];
    CHECK(checkFloorVoid(voidOf(rectangle(1.0, 1.0, 3.0, 3.0)), p.plan, f2).ok());
    CHECK(checkFloorVoid(voidOf(rectangle(1.0, 1.0, 3.0, 3.0), "f3"), p.plan, f2).ok());

    CHECK_FALSE(checkFloorVoid(voidOf(rectangle(1.0, 1.0, 3.0, 3.0)), p.plan, f1).ok());
    CHECK_FALSE(checkFloorVoid(voidOf({{1.0, 1.0}, {3.0, 3.0}, {3.0, 1.0}, {1.0, 3.0}}), p.plan, f2).ok());
    CHECK_FALSE(checkFloorVoid(voidOf(rectangle(4.0, 4.0, 8.0, 8.0)), p.plan, f2).ok());
    CHECK_FALSE(checkFloorVoid(voidOf(rectangle(1.0, 1.0, 3.0, 3.0), "f1"), p.plan, f2).ok());
    CHECK_FALSE(checkFloorVoid(voidOf(rectangle(1.0, 1.0, 3.0, 3.0), "f2"), p.plan, f2).ok());
    CHECK(checkFloorVoid(voidOf(rectangle(1.0, 1.0, 3.0, 3.0), "f9"), p.plan, f2).code == ErrorCode::NotFound);

    FloorVoid v = voidOf(rectangle(1.0, 1.0, 3.0, 3.0));
    v.railingStyle = "no_such_style";
    CHECK_FALSE(checkFloorVoid(v, p.plan, f2).ok());
    v.railing = false;
    CHECK(checkFloorVoid(v, p.plan, f2).ok());
    v = voidOf(rectangle(1.0, 1.0, 3.0, 3.0));
    v.railingHeight = 2.0; // glass stands 1.5 m at most
    CHECK_FALSE(checkFloorVoid(v, p.plan, f2).ok());
    v.railingStyle = "posts_rails";
    CHECK(checkFloorVoid(v, p.plan, f2).ok());

    CHECK_FALSE(AddFloorVoidCommand("f1", voidOf(rectangle(1.0, 1.0, 3.0, 3.0))).apply(p).ok());
    CHECK(p.plan.floors[0].voids.empty());
}

TEST_CASE("the plan rules for a void's own values name the field", "[core][void][plan]")
{
    Project p = tower(2);
    FloorVoid v = voidOf(rectangle(1.0, 1.0, 3.0, 3.0));
    v.id = "vd1";
    p.plan.floors[1].voids.push_back(v);
    test::requireOk(checkPlan(p.plan));

    const auto whereOf = [&](const FloorVoid& bad) {
        Plan plan = p.plan;
        plan.floors[1].voids[0] = bad;
        return checkPlan(plan).where;
    };
    FloorVoid bad = v;
    bad.railingHeight = 0.1;
    CHECK(whereOf(bad) == "/floors/1/voids/0/railing_height");
    bad = v;
    bad.outline = {{1.0, 1.0}, {1.05, 1.0}, {1.0, 1.05}};
    CHECK(whereOf(bad) == "/floors/1/voids/0/outline");
    bad = v;
    bad.railingStyle = "";
    CHECK(whereOf(bad) == "/floors/1/voids/0/railing_style");
    bad = v;
    bad.glassMaterial = "bad name";
    CHECK(whereOf(bad) == "/floors/1/voids/0/glass_material");
}

TEST_CASE("the build says why a void is left out or opens less", "[core][void][build]")
{
    Project p = tower(3);
    FloorVoid crossing = voidOf({{1.0, 1.0}, {3.0, 3.0}, {3.0, 1.0}, {1.0, 3.0}});
    crossing.id = "vd1";
    FloorVoid lost = voidOf(rectangle(1.0, 1.0, 2.0, 2.0), "gone");
    lost.id = "vd2";
    FloorVoid odd = voidOf(rectangle(3.0, 3.0, 4.0, 4.0));
    odd.id = "vd3";
    odd.railingStyle = "no_such_style";
    p.plan.floors[1].voids = {crossing, lost, odd};

    const BuildPlan plan = makeBuildPlan(p, {});
    CHECK(planHas(plan, "void_outline_invalid", "vd1"));
    CHECK(planHas(plan, "void_floor_missing", "vd2"));
    CHECK(planHas(plan, "void_railing_style_unknown", "vd3"));
    CHECK(partsOf(plan, 1, "vd1").empty());
    CHECK(partsOf(plan, 2, "vd2").empty());
    CHECK(partsOf(plan, 1, "vd2").size() == 1);
    CHECK(partsOf(plan, 1, "vd3").size() == 1);
    const std::vector<double> levels = floorElevations(p.plan);
    CHECK(floorVoidHoles(p.plan, 1, levels).floorHoles.size() == 2);
    CHECK(floorVoidHoles(p.plan, 2, levels).floorHoles.empty());
}

TEST_CASE("a void is removed and put back by its command", "[core][void][commands]")
{
    Project p = tower(2);
    const Id id = addVoid(p, "f2", voidOf(rectangle(1.0, 1.0, 3.0, 3.0)));
    RemoveFloorVoidCommand remove(id);
    test::requireOk(remove.apply(p));
    CHECK(p.plan.floors[1].voids.empty());
    remove.undo(p);
    REQUIRE(p.plan.floors[1].voids.size() == 1);
    CHECK(p.plan.floors[1].voids[0].id == id);
}

TEST_CASE("the void rail offers its post and panel roles", "[core][void][partasset]")
{
    Project p = tower(2);
    const Id id = addVoid(p, "f2", voidOf(rectangle(1.5, 1.5, 4.5, 4.5)));
    std::vector<std::string> hosts;
    for (const PartAssetHost* host : allPartAssetHosts()) hosts.emplace_back(host->id());
    CHECK(std::find(hosts.begin(), hosts.end(), "floor_void") != hosts.end());
    const std::vector<PartAssetRoleOf> roles = partAssetRolesFor(p.plan, id);
    for (const std::string role : {"post", "panel"}) {
        INFO(role);
        CHECK(std::any_of(roles.begin(), roles.end(), [&](const PartAssetRoleOf& r) { return r.role.role == role; }));
        CHECK(partAssetField(p.plan, id, role) != nullptr);
    }
    CHECK(partAssetField(p.plan, id, "bay") == nullptr);
}

TEST_CASE("void rail posts and panels take their assets in place of Plynth's", "[core][void][partasset][build]")
{
    Project p = tower(2);
    const Id id = addVoid(p, "f2", voidOf(rectangle(1.5, 1.5, 4.5, 4.5)));
    const BuildPlan bare = makeBuildPlan(p, railLibrary());
    REQUIRE(partsOf(bare, 1, id).size() == 1);
    const BuildPart plain = *partsOf(bare, 1, id)[0];
    CHECK(placementsOf(bare, 1, id, "post").empty());
    CHECK(placementsOf(bare, 1, id, "panel").empty());

    *partAssetField(p.plan, id, "post") = kit("rail_post");
    *partAssetField(p.plan, id, "panel") = kit("rail_panel");
    const BuildPlan swapped = makeBuildPlan(p, railLibrary());
    for (const BuildProblem& problem : swapped.problems) {
        INFO(problem.code + ": " + problem.message);
        CHECK(problem.object != id);
    }
    // The rail's line is 3.1 m a side, so each side has three bays.
    const std::vector<PartAssetPlacement> posts = placementsOf(swapped, 1, id, "post");
    const std::vector<PartAssetPlacement> panels = placementsOf(swapped, 1, id, "panel");
    CHECK(posts.size() == 12);
    CHECK(panels.size() == 12);
    REQUIRE_FALSE(posts.empty());
    REQUIRE_FALSE(panels.empty());
    CHECK(posts[0].kind == "void_railing");
    CHECK(posts[0].build.asset == "rail_post");
    CHECK(posts[0].object == "f2_" + id + "_Post_01");
    CHECK(panels[0].object == "f2_" + id + "_Panel_01");
    const std::vector<double> levels = floorElevations(p.plan);
    CHECK(std::abs(posts[0].build.location.z - levels[1]) < 1e-9);
    REQUIRE(partsOf(swapped, 1, id).size() == 1);
    CHECK(partsOf(swapped, 1, id)[0]->prisms.size() < plain.prisms.size());
    CHECK(std::any_of(swapped.assets.begin(), swapped.assets.end(), [](const BuildAsset& a) { return a.id == "rail_panel"; }));

    test::TempDir tmp("void-swap");
    const Json job = makeBuildJob(p, swapped, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    CHECK(job["params"]["floors"][1].contains("part_assets"));
    CHECK_FALSE(job["params"]["floors"][0].contains("part_assets"));
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("void rails fall back to Plynth's when the asset is missing", "[core][void][partasset][build]")
{
    Project p = tower(2);
    const Id id = addVoid(p, "f2", voidOf(rectangle(1.5, 1.5, 4.5, 4.5)));
    const BuildPlan bare = makeBuildPlan(p, railLibrary());
    REQUIRE(partsOf(bare, 1, id).size() == 1);
    for (const std::string role : {"post", "panel"}) {
        INFO(role);
        Project q = p;
        *partAssetField(q.plan, id, role) = kit("gone");
        const BuildPlan fallen = makeBuildPlan(q, railLibrary());
        CHECK(planHas(fallen, "missing_asset", id));
        CHECK(placementsOf(fallen, 1, id, role).empty());
        REQUIRE(partsOf(fallen, 1, id).size() == 1);
        CHECK(*partsOf(fallen, 1, id)[0] == *partsOf(bare, 1, id)[0]);

        test::TempDir tmp("void-gone");
        const Json job = makeBuildJob(q, fallen, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
        CHECK_FALSE(job["params"]["floors"][1].contains("part_assets"));
    }
}

TEST_CASE("void rails fall back to Plynth's when the asset cannot fit", "[core][void][partasset][build]")
{
    Project p = tower(2);
    const Id id = addVoid(p, "f2", voidOf(rectangle(1.5, 1.5, 4.5, 4.5)));
    const BuildPlan bare = makeBuildPlan(p, railLibrary());
    REQUIRE(partsOf(bare, 1, id).size() == 1);
    for (const std::string role : {"post", "panel"}) {
        INFO(role);
        Project q = p;
        *partAssetField(q.plan, id, role) = kit("huge_kit");
        const BuildPlan fallen = makeBuildPlan(q, railLibrary());
        CHECK(planHas(fallen, "part_asset_cannot_fit", id));
        CHECK(placementsOf(fallen, 1, id, role).empty());
        REQUIRE(partsOf(fallen, 1, id).size() == 1);
        CHECK(*partsOf(fallen, 1, id)[0] == *partsOf(bare, 1, id)[0]);
    }
}

TEST_CASE("a void with assets builds as before without a library", "[core][void][partasset][build]")
{
    Project p = tower(2);
    const Id id = addVoid(p, "f2", voidOf(rectangle(1.5, 1.5, 4.5, 4.5)));
    const BuildPlan before = makeBuildPlan(p, {});
    *partAssetField(p.plan, id, "post") = kit("rail_post");
    *partAssetField(p.plan, id, "panel") = kit("rail_panel");
    const BuildPlan after = makeBuildPlan(p, {});
    CHECK(after.floorParts == before.floorParts);
    for (const std::vector<PartAssetPlacement>& list : after.partAssets) CHECK(list.empty());
}

TEST_CASE("a false ceiling stops at a void above its room", "[core][floorvoid][falseceiling]")
{
    Project p = tower(2);
    p.plan.floors[0].rooms[0].falseCeiling = FalseCeiling{};
    addVoid(p, "f2", voidOf(rectangle(2.0, 2.0, 3.0, 3.0)));
    const BuildPlan plan = makeBuildPlan(p, {});
    const Vec2 inside = planToWorld({2.5, 2.5});
    const Vec2 outside = planToWorld({4.5, 4.5});
    bool coversOutside = false;
    int boards = 0;
    for (const BuildPart& part : plan.floorParts.at(0)) {
        if (part.kind != "false_ceiling") continue;
        for (const PartPrism& prism : part.prisms) {
            ++boards;
            bool in = insidePolygon(inside, prism.outline);
            for (const std::vector<Vec2>& hole : prism.holes) {
                if (insidePolygon(inside, hole)) in = false;
            }
            CHECK_FALSE(in);
            if (insidePolygon(outside, prism.outline)) coversOutside = true;
        }
    }
    CHECK(boards > 0);
    CHECK(coversOutside);
}

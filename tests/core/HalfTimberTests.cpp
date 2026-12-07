#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/HalfTimber.h>
#include <plynth/core/PartAssets.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/commands/OpeningCommands.h>
#include <plynth/core/commands/WallCommands.h>
#include <plynth/core/commands/WallFinishCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <functional>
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

// A Tudor house: the square with a door on w1, a window on w2 and braced framing on every wall's outside face.
Project tudorHouse()
{
    Project p = squareWithRoom();
    AddOpeningCommand door(test::doorOn("w1", 2.0));
    test::requireOk(door.apply(p));
    Opening window;
    window.wall = "w2";
    window.offset = 2.0;
    window.type = OpeningType::Window;
    window.width = 1.2;
    window.height = 1.2;
    window.sill = 0.9;
    AddOpeningCommand addWindow(window);
    test::requireOk(addWindow.apply(p));
    for (const char* wall : {"w1", "w2", "w3", "w4"}) {
        SetWallHalfTimberCommand set(wall, HalfTimber{});
        test::requireOk(set.apply(p));
    }
    return p;
}

// The part of the first floor with an id and a kind. Null when there is none.
const BuildPart* partOf(const BuildPlan& plan, const Id& id, const std::string& kind)
{
    for (const BuildPart& part : plan.floorParts.at(0)) {
        if (part.id == id && part.kind == kind) return &part;
    }
    return nullptr;
}

// The placements of one part and role on the first floor.
std::vector<PartAssetPlacement> placementsOf(const BuildPlan& plan, const Id& id, const std::string& role)
{
    std::vector<PartAssetPlacement> out;
    if (plan.partAssets.empty()) return out;
    for (const PartAssetPlacement& p : plan.partAssets[0]) {
        if (p.part == id && p.role == role) out.push_back(p);
    }
    return out;
}

// Whether the build plan lists a problem with this code about an object.
bool planHas(const BuildPlan& plan, const std::string& code, const Id& object)
{
    return std::any_of(plan.problems.begin(), plan.problems.end(),
                       [&](const BuildProblem& p) { return p.code == code && p.object == object; });
}

// A library with a bay panel that fits the bays of a plain 4 metre wall, and one far too big.
BuildAssetSource bayLibrary()
{
    return [](std::string_view id) -> std::optional<BuildAssetState> {
        const std::filesystem::path path = "C:/library/items/kit/asset.blend";
        if (id == "bay_kit") return BuildAssetState{path, false, "", {}, ItemSize{1.0, 0.03, 1.0}};
        if (id == "huge_kit") return BuildAssetState{path, false, "", {}, ItemSize{20.0, 20.0, 20.0}};
        return std::nullopt;
    };
}

// A part asset naming a catalog id.
PartAsset kit(const std::string& id)
{
    PartAsset a;
    a.id = id;
    a.size = {1.0, 0.03, 1.0};
    return a;
}

// The framing values with one change, checked under the path "/w".
Status checkedWith(const std::function<void(HalfTimber&)>& change)
{
    HalfTimber t;
    change(t);
    return checkHalfTimberValues(t, "/w");
}

}

TEST_CASE("the half-timber defaults are valid", "[core][halftimber][contract433]")
{
    CHECK(checkHalfTimberValues(HalfTimber{}, "").ok());
    CHECK(HalfTimber{}.pattern == "braced");
    CHECK(kHalfTimberFlushDepth == 0.005);
    CHECK(findHalfTimberPattern("No Such") == nullptr);
}

TEST_CASE("half-timber values out of range are refused with where they are", "[core][halftimber]")
{
    CHECK(checkedWith([](HalfTimber& t) { t.pattern = "Bad Name"; }).where == "/w/pattern");
    CHECK(checkedWith([](HalfTimber& t) { t.spacing = 0.1; }).where == "/w/spacing");
    CHECK(checkedWith([](HalfTimber& t) { t.memberWidth = 0.01; }).where == "/w/member_width");
    CHECK(checkedWith([](HalfTimber& t) {
              t.memberWidth = 0.4;
              t.spacing = 0.8;
          }).ok());
    CHECK(checkedWith([](HalfTimber& t) {
              t.memberWidth = 0.4;
              t.spacing = 0.7;
          }).where == "/w/member_width");
    CHECK(checkedWith([](HalfTimber& t) { t.depth = 0.3; }).where == "/w/depth");
    CHECK(checkedWith([](HalfTimber& t) { t.depth = 0.0; }).ok());
    CHECK(checkedWith([](HalfTimber& t) { t.bottom = -0.1; }).where == "/w/bottom");
    CHECK(checkedWith([](HalfTimber& t) { t.top = 0.3; }).where == "/w/top");
    CHECK(checkedWith([](HalfTimber& t) { t.material = "no good"; }).where == "/w/material");
    CHECK(checkedWith([](HalfTimber& t) { t.pattern = "unknown_one"; }).ok());
    CHECK(checkHalfTimberValues([] {
              HalfTimber t;
              t.spacing = 0.1;
              return t;
          }(), "").where.empty());
}

TEST_CASE("the four built in half-timber patterns are registered in order", "[core][halftimber]")
{
    std::vector<std::string> ids;
    for (const HalfTimberPattern* p : allHalfTimberPatterns()) ids.emplace_back(p->id());
    for (const char* id : {"panels", "braced", "close_studding", "cross"}) {
        INFO(id);
        CHECK(std::find(ids.begin(), ids.end(), id) != ids.end());
    }
    CHECK(std::find(ids.begin(), ids.end(), "panels") < std::find(ids.begin(), ids.end(), "cross"));
    const TimberBay bay{0.1, 1.1, 0.1, 1.4};
    const HalfTimber timber;
    CHECK(findHalfTimberPattern("panels")->members(bay, timber).empty());
    CHECK(findHalfTimberPattern("braced")->members(bay, timber).size() == 1);
    CHECK(findHalfTimberPattern("cross")->members(bay, timber).size() == 2);
    const std::vector<TimberMember> studs = findHalfTimberPattern("close_studding")->members(bay, timber);
    REQUIRE(studs.size() == 2);
    for (const TimberMember& m : studs) {
        CHECK(m.start.x == Approx(m.end.x));
        CHECK(m.start.x > bay.left);
        CHECK(m.start.x < bay.right);
    }
    CHECK_FALSE(registerHalfTimberPattern(nullptr));
}

TEST_CASE("setting half-timber on a wall is one undo step and refuses unknown patterns", "[core][halftimber][commands]")
{
    Project p = test::squareProjectWithWalls();
    const Plan before = p.plan;
    HalfTimber timber;
    timber.pattern = "cross";
    timber.side = WallSide::Left;
    SetWallHalfTimberCommand set("w1", timber);
    test::requireOk(set.apply(p));
    REQUIRE(p.plan.floors[0].walls[0].halfTimber.has_value());
    CHECK(p.plan.floors[0].walls[0].halfTimber->pattern == "cross");
    test::requirePlanValid(p.plan);
    set.undo(p);
    CHECK(p.plan == before);

    HalfTimber unknown;
    unknown.pattern = "herringbone_plus";
    CHECK(SetWallHalfTimberCommand("w1", unknown).apply(p).code == ErrorCode::NotFound);
    HalfTimber bad;
    bad.spacing = 50.0;
    CHECK(SetWallHalfTimberCommand("w1", bad).apply(p).code == ErrorCode::InvalidValue);
    CHECK(SetWallHalfTimberCommand("w9", HalfTimber{}).apply(p).code == ErrorCode::NotFound);

    test::requireOk(SetWallHalfTimberCommand("w1", HalfTimber{}).apply(p));
    SetWallHalfTimberCommand clear("w1", std::nullopt);
    test::requireOk(clear.apply(p));
    CHECK_FALSE(p.plan.floors[0].walls[0].halfTimber.has_value());
    clear.undo(p);
    CHECK(p.plan.floors[0].walls[0].halfTimber.has_value());
}

TEST_CASE("a Tudor house builds framing on each outside face that never crosses an opening", "[core][halftimber]")
{
    const Project p = tudorHouse();
    const BuildPlan plan = makeBuildPlan(p, {});
    for (const char* wall : {"w1", "w2", "w3", "w4"}) {
        INFO(wall);
        const BuildPart* part = partOf(plan, wall, "half_timber");
        REQUIRE(part != nullptr);
        CHECK(part->object == std::string("f1_") + wall + "_HalfTimber");
        CHECK_FALSE(part->faces.empty());
        CHECK(part->collision.empty());
        for (const PartFace& face : part->faces) CHECK(face.slot.rfind("Timber", 0) == 0);
    }

    // w1 runs along the top of the plan with the room below it, so its outside face is at world y 0.1 and the
    // members stand 0.03 proud of it.
    const BuildPart* front = partOf(plan, "w1", "half_timber");
    for (const PartFace& face : front->faces) {
        for (const Vec3& point : face.outline) {
            CHECK(point.y >= 0.1 - 1e-6);
            CHECK(point.y <= 0.13 + 1e-6);
            CHECK(point.z >= -1e-6);
            CHECK(point.z <= 3.0 + 1e-6);
            // The door is 0.9 wide at 2.0 along w1 and 2.1 high: no member corner lies inside it.
            const bool inDoor = point.x > 1.55 + 1e-6 && point.x < 2.45 - 1e-6 && point.z < 2.1 - 1e-6;
            CHECK_FALSE(inDoor);
        }
    }
    for (const BuildProblem& problem : plan.problems) CHECK(problem.code.rfind("half_timber", 0) != 0);

    test::TempDir tmp("half-timber-job");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("half-timber with no side set goes on the face that looks into no room", "[core][halftimber]")
{
    Project p = squareWithRoom();
    test::requireOk(SetWallHalfTimberCommand("w1", HalfTimber{}).apply(p));
    REQUIRE(partOf(makeBuildPlan(p, {}), "w1", "half_timber") != nullptr);
    HalfTimber inside;
    inside.side = WallSide::Right;
    test::requireOk(SetWallHalfTimberCommand("w1", inside).apply(p));
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partOf(plan, "w1", "half_timber");
    REQUIRE(part != nullptr);
    for (const PartFace& face : part->faces) {
        for (const Vec3& point : face.outline) CHECK(point.y <= -0.1 + 1e-6);
    }
}

TEST_CASE("half-timber on a wall that is not solid is left out and reported", "[core][halftimber]")
{
    Project p = squareWithRoom();
    test::requireOk(SetWallHalfTimberCommand("w1", HalfTimber{}).apply(p));
    test::requireOk(SetWallKindCommand("w1", WallKind::Open).apply(p));
    const BuildPlan plan = makeBuildPlan(p, {});
    CHECK(partOf(plan, "w1", "half_timber") == nullptr);
    CHECK(planHas(plan, "half_timber_not_solid", "w1"));
}

TEST_CASE("an unknown pattern builds only posts and rails and says so", "[core][halftimber]")
{
    Project p = squareWithRoom();
    HalfTimber timber;
    timber.pattern = "panels";
    test::requireOk(SetWallHalfTimberCommand("w3", timber).apply(p));
    const BuildPlan panels = makeBuildPlan(p, {});
    p.plan.floors[0].walls[2].halfTimber->pattern = "not_registered";
    const BuildPlan unknown = makeBuildPlan(p, {});
    CHECK(planHas(unknown, "half_timber_pattern_missing", "w3"));
    const BuildPart* a = partOf(panels, "w3", "half_timber");
    const BuildPart* b = partOf(unknown, "w3", "half_timber");
    REQUIRE(a);
    REQUIRE(b);
    CHECK(a->faces == b->faces);
    timber.pattern = "cross";
    p.plan.floors[0].walls[2].halfTimber = timber;
    const BuildPlan crossedPlan = makeBuildPlan(p, {});
    const BuildPart* crossed = partOf(crossedPlan, "w3", "half_timber");
    REQUIRE(crossed);
    CHECK(crossed->faces.size() > a->faces.size());
}

TEST_CASE("a plan without half-timber builds no framing and lists no half-timber kind", "[core][halftimber]")
{
    const Project p = squareWithRoom();
    const BuildPlan plan = makeBuildPlan(p, {});
    for (const BuildPart& part : plan.floorParts.at(0)) CHECK(part.kind != "half_timber");
    for (const PartMaker* maker : allPartMakers()) {
        if (maker->id() == "half_timber") CHECK_FALSE(maker->listedFor(p));
    }
    CHECK_FALSE(planToJson(p.plan)["floors"][0]["walls"][0].contains("half_timber"));
}

TEST_CASE("half-timber round trips through the plan file", "[core][halftimber][json]")
{
    Project p = tudorHouse();
    p.plan.floors[0].walls[0].halfTimber->top = 2.4;
    p.plan.floors[0].walls[0].halfTimber->material = "oak";
    const PlanRead read = planFromJson(planToJson(p.plan));
    test::requireOk(read.status);
    CHECK(read.plan == p.plan);
}

TEST_CASE("the half-timber bay takes its asset in place of every member", "[core][halftimber][partasset][build]")
{
    Project p = tudorHouse();
    const std::vector<PartAssetRoleOf> roles = partAssetRolesFor(p.plan, "w3");
    CHECK(std::any_of(roles.begin(), roles.end(), [](const PartAssetRoleOf& r) { return r.role.role == "bay"; }));
    std::optional<PartAsset>* field = partAssetField(p.plan, "w3", "bay");
    REQUIRE(field);
    *field = kit("bay_kit");
    const BuildPlan swapped = makeBuildPlan(p, bayLibrary());
    CHECK(partOf(swapped, "w3", "half_timber") == nullptr);
    CHECK(partOf(swapped, "w1", "half_timber") != nullptr);
    const std::vector<PartAssetPlacement> placed = placementsOf(swapped, "w3", "bay");
    REQUIRE(placed.size() == 8);
    CHECK(placed[0].kind == "half_timber");
    CHECK(placed[0].build.asset == "bay_kit");
    CHECK(placed[0].object.find("w3_Bay_01") != std::string::npos);
    CHECK_FALSE(planHas(swapped, "part_asset_cannot_fit", "w3"));
    CHECK_FALSE(planHas(swapped, "missing_asset", "w3"));

    test::TempDir tmp("half-timber-swap");
    const Json job = makeBuildJob(p, swapped, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    CHECK(job["params"]["floors"][0].contains("part_assets"));
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("the half-timber bay falls back to Plynth's members when its asset is missing or cannot fit",
          "[core][halftimber][partasset][build]")
{
    Project p = tudorHouse();
    const BuildPlan bare = makeBuildPlan(p, bayLibrary());
    const BuildPart* plain = partOf(bare, "w3", "half_timber");
    REQUIRE(plain);
    for (const std::string asset : {"gone", "huge_kit"}) {
        INFO(asset);
        *partAssetField(p.plan, "w3", "bay") = kit(asset);
        const BuildPlan fallen = makeBuildPlan(p, bayLibrary());
        CHECK(planHas(fallen, asset == "gone" ? "missing_asset" : "part_asset_cannot_fit", "w3"));
        CHECK(placementsOf(fallen, "w3", "bay").empty());
        const BuildPart* own = partOf(fallen, "w3", "half_timber");
        REQUIRE(own);
        CHECK(*own == *plain);
    }
    *partAssetField(p.plan, "w3", "bay") = kit("bay_kit");
    const BuildPlan noLibrary = makeBuildPlan(p, {});
    const BuildPart* own = partOf(noLibrary, "w3", "half_timber");
    REQUIRE(own);
    CHECK(*own == *plain);
}

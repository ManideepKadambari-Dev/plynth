#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildGeometry.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/Collision.h>
#include <plynth/core/Items.h>
#include <plynth/core/PartAssets.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/SplitLevels.h>
#include <plynth/core/Stairs.h>
#include <plynth/core/commands/PartAssetCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// A floor of two rooms side by side: a on the left (x 0 to 4) and b on the right (x 4 to 8), 4 m deep, divided by wall
// w7 on x = 4. The ceiling is 3 m and the slab 0.2 m.
Floor twoRooms(double aLevel, double bLevel)
{
    Floor f;
    f.id = "f1";
    f.name = "Floor 1";
    f.ceilingHeight = 3.0;
    f.slabThickness = 0.2;
    f.points = {{"p1", 0.0, 0.0, 0.0}, {"p2", 4.0, 0.0, 0.0}, {"p3", 8.0, 0.0, 0.0},
                {"p4", 8.0, 4.0, 0.0}, {"p5", 4.0, 4.0, 0.0}, {"p6", 0.0, 4.0, 0.0}};
    const char* ends[7][2] = {{"p1", "p2"}, {"p2", "p3"}, {"p3", "p4"}, {"p4", "p5"}, {"p5", "p6"}, {"p6", "p1"}, {"p2", "p5"}};
    for (int i = 0; i < 7; ++i) {
        Wall w;
        w.id = "w" + std::to_string(i + 1);
        w.from = ends[i][0];
        w.to = ends[i][1];
        w.thickness = 0.2;
        f.walls.push_back(w);
    }
    Room a;
    a.id = "ra";
    a.walls = {"w1", "w7", "w5", "w6"};
    a.levelOffset = aLevel;
    Room b;
    b.id = "rb";
    b.walls = {"w2", "w3", "w4", "w7"};
    b.levelOffset = bLevel;
    f.rooms = {a, b};
    return f;
}

// The project of two rooms with a door o1 in the dividing wall at the middle.
Project twoRoomProject(double aLevel, double bLevel)
{
    Project p = test::squareProjectWithWalls();
    p.plan.floors[0] = twoRooms(aLevel, bLevel);
    Opening door = test::doorOn("w7", 2.0);
    door.id = "o1";
    p.plan.floors[0].openings.push_back(door);
    return p;
}

// Whether the plan lists a problem with this code about an object.
bool hasProblem(const BuildPlan& plan, const std::string& code, const Id& object)
{
    return std::any_of(plan.problems.begin(), plan.problems.end(),
                       [&](const BuildProblem& p) { return p.code == code && p.object == object; });
}

// The level step parts of the first floor.
std::vector<BuildPart> stepParts(const BuildPlan& plan)
{
    std::vector<BuildPart> out;
    for (const BuildPart& part : plan.floorParts.at(0)) {
        if (part.kind == "level_step") out.push_back(part);
    }
    return out;
}

}

TEST_CASE("a room's level is its offset and the floor's ceiling unless it has its own", "[core][levels]")
{
    Floor f = twoRooms(0.0, 0.3);
    CHECK(roomLevel(f, f.rooms[0]).floor == Approx(0.0));
    CHECK(roomLevel(f, f.rooms[0]).ceiling == Approx(3.0));
    CHECK(roomLevel(f, f.rooms[1]).floor == Approx(0.3));
    CHECK(roomLevel(f, f.rooms[1]).ceiling == Approx(3.0));

    f.rooms[0].ceilingHeight = 2.4;
    CHECK(roomLevel(f, f.rooms[0]).ceiling == Approx(2.4));
    f.rooms[1].ceilingHeight = 2.4;
    CHECK(roomLevel(f, f.rooms[1]).ceiling == Approx(2.7));

    f.rooms[0].ceilingHeight = 5.0;
    CHECK(roomLevel(f, f.rooms[0]).ceiling == Approx(5.0));
    Plan plan;
    plan.floors = {f};
    const std::optional<Plan> limited = limitedLevels(plan);
    REQUIRE(limited);
    CHECK(roomLevel(limited->floors[0], limited->floors[0].rooms[0]).ceiling == Approx(3.0));
}

TEST_CASE("a level that would leave too little headroom is lowered", "[core][levels]")
{
    Floor f = twoRooms(0.0, 3.0);
    CHECK(roomLevel(f, f.rooms[1]).floor == Approx(1.0));
    f.ceilingHeight = 2.0;
    CHECK(roomLevel(f, f.rooms[1]).floor == Approx(0.0));
}

TEST_CASE("a floor with no split levels answers 0 everywhere", "[core][levels]")
{
    const Floor f = twoRooms(0.0, 0.0);
    CHECK_FALSE(usesSplitLevels(f));
    CHECK(lowestLevel(f) == 0.0);
    CHECK(levelAt(f, {6.0, 2.0}) == 0.0);
    CHECK(doorSteps(f).empty());
}

TEST_CASE("levelAt and lowestLevel follow the rooms", "[core][levels]")
{
    const Floor f = twoRooms(-0.45, 0.3);
    CHECK(usesSplitLevels(f));
    CHECK(levelAt(f, {2.0, 2.0}) == Approx(-0.45));
    CHECK(levelAt(f, {6.0, 2.0}) == Approx(0.3));
    CHECK(levelAt(f, {20.0, 20.0}) == 0.0);
    CHECK(lowestLevel(f) == Approx(-0.45));
    CHECK(lowestLevel(twoRooms(0.0, 0.3)) == 0.0);
}

TEST_CASE("a room's floor and ceiling are built at its own level", "[core][levels][build]")
{
    Floor f = twoRooms(0.0, 0.3);
    f.rooms[1].ceilingHeight = 2.5;
    const std::optional<RoomBuild> a = roomBuild(f, f.rooms[0], 0.0);
    const std::optional<RoomBuild> b = roomBuild(f, f.rooms[1], 0.0);
    REQUIRE(a);
    REQUIRE(b);
    CHECK(a->floorZ == Approx(0.0));
    CHECK(a->ceilingZ == Approx(3.0));
    CHECK(b->floorZ == Approx(0.3));
    CHECK(b->ceilingZ == Approx(2.8));
    const std::optional<RoomBuild> up = roomBuild(f, f.rooms[1], 3.2);
    REQUIRE(up);
    CHECK(up->floorZ == Approx(3.5));
}

TEST_CASE("the walls of a floor with a sunken room go down to its floor", "[core][levels][build]")
{
    const std::vector<WallSolid> sunk = wallSolids(twoRooms(-0.45, 0.0));
    REQUIRE_FALSE(sunk.empty());
    for (const WallSolid& solid : sunk) {
        CHECK(solid.bottom == Approx(-0.45));
        CHECK(solid.height == Approx(3.0));
    }
    for (const WallSolid& solid : wallSolids(twoRooms(0.0, 0.3))) CHECK(solid.bottom == 0.0);
    for (const WallSolid& solid : wallSolids(twoRooms(0.0, 0.0))) CHECK(solid.bottom == 0.0);
}

TEST_CASE("a door stands at the higher of the two levels it joins", "[core][levels][build]")
{
    Floor raised = twoRooms(0.0, 0.3);
    Opening door = test::doorOn("w7", 2.0);
    door.id = "o1";
    raised.openings.push_back(door);
    const OpeningLevel level = openingLevel(raised, raised.openings[0]);
    CHECK(level.base() == Approx(0.3));
    const OpeningBuildResult built = openingBuild(raised, raised.openings[0], 0.0);
    test::requireOk(built.status);
    CHECK(built.opening.sill == Approx(0.3));
    CHECK(built.opening.height == Approx(2.1));
    double lowest = 1e9;
    for (const Vec3& p : built.opening.cutter.right) lowest = std::min(lowest, p.z);
    CHECK(lowest == Approx(0.3 - kBuildCutMargin));

    Floor sunken = twoRooms(-0.45, 0.0);
    sunken.openings.push_back(door);
    CHECK(openingLevel(sunken, sunken.openings[0]).base() == Approx(0.0));
    CHECK(openingBuild(sunken, sunken.openings[0], 0.0).opening.sill == Approx(0.0));

    Floor plain = twoRooms(0.0, 0.0);
    plain.openings.push_back(door);
    CHECK(openingBuild(plain, plain.openings[0], 0.0).opening.sill == Approx(0.0));
}

TEST_CASE("a window on the outside of a raised room rises with it", "[core][levels][build]")
{
    Floor f = twoRooms(0.0, 0.3);
    Opening window;
    window.id = "o2";
    window.wall = "w3";
    window.offset = 2.0;
    window.type = OpeningType::Window;
    window.width = 1.2;
    window.height = 1.2;
    window.sill = 0.9;
    f.openings.push_back(window);
    const OpeningBuildResult built = openingBuild(f, f.openings[0], 0.0);
    test::requireOk(built.status);
    CHECK(built.opening.sill == Approx(1.2));
}

TEST_CASE("steps are made on the lower side of a door between levels", "[core][levels][build]")
{
    const BuildPlan plan = makeBuildPlan(twoRoomProject(0.0, 0.3), {});
    const std::vector<BuildPart> parts = stepParts(plan);
    REQUIRE(parts.size() == 1);
    CHECK(parts[0].object == "f1_o1_Steps");
    CHECK(parts[0].id == "o1");
    REQUIRE(parts[0].prisms.size() == 1);
    CHECK(parts[0].prisms[0].bottom == Approx(0.0));
    CHECK(parts[0].prisms[0].top == Approx(0.15));
    for (const Vec2& p : parts[0].prisms[0].outline) {
        CHECK(p.x < 4.0);
        CHECK(p.x > 3.5);
        CHECK(std::fabs(p.y) < 2.5);
    }
    CHECK(signedArea(parts[0].prisms[0].outline) > 0.0);
    CHECK(parts[0].collision.size() == 1);
}

TEST_CASE("a deeper drop gets more steps, each one lower than the one before", "[core][levels][build]")
{
    const BuildPlan plan = makeBuildPlan(twoRoomProject(0.0, -0.6), {});
    const std::vector<BuildPart> parts = stepParts(plan);
    REQUIRE(parts.size() == 1);
    REQUIRE(parts[0].prisms.size() == 3);
    CHECK(parts[0].prisms[0].bottom == Approx(-0.6));
    CHECK(parts[0].prisms[0].top == Approx(-0.15));
    CHECK(parts[0].prisms[1].top == Approx(-0.3));
    CHECK(parts[0].prisms[2].top == Approx(-0.45));
    for (const BuildPart& part : parts) {
        for (const PartPrism& prism : part.prisms) {
            for (const Vec2& p : prism.outline) CHECK(p.x > 4.0);
        }
    }
}

TEST_CASE("no steps are made when steps at doors are off or the drop is too tall", "[core][levels][build]")
{
    Project off = twoRoomProject(0.0, 0.6);
    off.plan.floors[0].stepsAtDoors = false;
    BuildPlan plan = makeBuildPlan(off, {});
    CHECK(stepParts(plan).empty());
    CHECK(hasProblem(plan, "door_level_drop", "o1"));

    Project tall = twoRoomProject(0.0, 1.2);
    plan = makeBuildPlan(tall, {});
    CHECK(stepParts(plan).empty());
    CHECK(hasProblem(plan, "door_step_too_tall", "o1"));

    plan = makeBuildPlan(twoRoomProject(0.0, 0.3), {});
    CHECK_FALSE(hasProblem(plan, "door_step_too_tall", "o1"));
    CHECK_FALSE(hasProblem(plan, "door_level_drop", "o1"));
}

TEST_CASE("a plan without split levels builds as before", "[core][levels][build]")
{
    const Project p = twoRoomProject(0.0, 0.0);
    const BuildPlan plan = makeBuildPlan(p, {});
    CHECK(stepParts(plan).empty());
    for (const BuildProblem& problem : plan.problems) {
        CHECK(problem.code.find("room_level") == std::string::npos);
        CHECK(problem.code.find("door_") == std::string::npos);
    }
    REQUIRE_FALSE(plan.floors.empty());
    for (const WallSolid& solid : plan.floors[0].wallSolids) CHECK(solid.bottom == 0.0);
    for (const RoomBuild& room : plan.floors[0].rooms) {
        CHECK(room.floorZ == Approx(0.0));
        CHECK(room.ceilingZ == Approx(3.0));
    }
    REQUIRE(plan.floors[0].openings.size() == 1);
    CHECK(plan.floors[0].openings[0].sill == Approx(0.0));
    CHECK_FALSE(limitedLevels(p.plan).has_value());
    CHECK(levelProblems(p.plan).empty());
}

TEST_CASE("the build job carries the bottom of the walls only when it is not 0", "[core][levels][build]")
{
    test::TempDir tmp("split-levels-job");
    const Project plain = twoRoomProject(0.0, 0.0);
    const BuildPlan plainPlan = makeBuildPlan(plain, {});
    Json job = makeBuildJob(plain, plainPlan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    for (const auto& solid : job["params"]["floors"][0]["wall_solids"]) CHECK_FALSE(solid.contains("bottom"));

    const Project sunk = twoRoomProject(-0.45, 0.0);
    const BuildPlan sunkPlan = makeBuildPlan(sunk, {});
    job = makeBuildJob(sunk, sunkPlan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    for (const auto& solid : job["params"]["floors"][0]["wall_solids"]) CHECK(solid.at("bottom").get<double>() == Approx(-0.45));
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
    const auto& rooms = job["params"]["floors"][0]["rooms"];
    bool found = false;
    for (const auto& room : rooms) {
        if (room.at("id") == "ra") {
            found = true;
            CHECK(room.at("floor_z").get<double>() == Approx(-0.45));
        }
    }
    CHECK(found);
}

TEST_CASE("the collision of the walls reaches down to the lowest floor", "[core][levels][build]")
{
    const Project sunk = twoRoomProject(-0.45, 0.0);
    const BuildPlan plan = makeBuildPlan(sunk, {});
    REQUIRE_FALSE(plan.collision.empty());
    double lowest = 1e9;
    for (const CollisionShape& shape : plan.collision[0]) {
        if (shape.kind != CollisionTargetKind::Walls) continue;
        for (const CollisionPiece& piece : shape.pieces) lowest = std::min(lowest, piece.bottom);
    }
    CHECK(lowest == Approx(-0.45));
}

TEST_CASE("a room sunk on a floor with a floor below is built at the floor's level", "[core][levels][build]")
{
    Plan plan;
    Floor f1 = twoRooms(0.0, 0.0);
    Floor f2 = twoRooms(-0.2, 0.0);
    f2.id = "f2";
    plan.floors = {f1, f2};
    const std::optional<Plan> limited = limitedLevels(plan);
    REQUIRE(limited);
    CHECK(limited->floors[1].rooms[0].levelOffset == 0.0);
    CHECK(limited->floors[0].rooms[0].levelOffset == 0.0);
    const std::vector<BuildProblem> problems = levelProblems(plan);
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].code == "room_level_sunk_in_slab");
    CHECK(problems[0].object == "ra");
    CHECK(problems[0].floor == "f2");
    CHECK(problems[0].severity == BuildSeverity::Warning);
}

TEST_CASE("a ceiling through the slab above and a room with no headroom are reported", "[core][levels][build]")
{
    Plan plan;
    Floor f = twoRooms(0.0, 1.5);
    f.rooms[0].ceilingHeight = 4.0;
    plan.floors = {f};
    const std::vector<BuildProblem> problems = levelProblems(plan);
    bool tall = false;
    bool high = false;
    for (const BuildProblem& p : problems) {
        if (p.code == "room_ceiling_too_tall" && p.object == "ra") tall = true;
        if (p.code == "room_level_too_high" && p.object == "rb") high = true;
    }
    CHECK(tall);
    CHECK(high);
    const std::optional<Plan> limited = limitedLevels(plan);
    REQUIRE(limited);
    CHECK(limited->floors[0].rooms[1].levelOffset == Approx(1.0));
}

TEST_CASE("an opening that would reach above its wall in a raised room is reported", "[core][levels][build]")
{
    Project p = twoRoomProject(0.0, 1.0);
    p.plan.floors[0].openings[0].height = 2.4;
    const BuildPlan plan = makeBuildPlan(p, {});
    CHECK(hasProblem(plan, "opening_above_wall", "o1"));
}

TEST_CASE("a stair starts at the level of its room and climbs the rest", "[core][levels][build]")
{
    Plan plan;
    Floor f1 = twoRooms(0.0, 0.3);
    Stair stair;
    stair.id = "s1";
    stair.type = "straight";
    stair.x = 6.0;
    stair.y = 1.0;
    f1.stairs = {stair};
    Floor f2;
    f2.id = "f2";
    plan.floors = {f1, f2};
    const StairLayout layout = stairLayout(plan, plan.floors[0], stair);
    test::requireOk(layout.status);
    CHECK(layout.startLevel == Approx(0.3));
    CHECK(layout.rise == Approx(2.9));
    CHECK(layout.riser <= kMaxRiser);

    Stair left = stair;
    left.x = 2.0;
    plan.floors[0].stairs = {left};
    const StairLayout flat = stairLayout(plan, plan.floors[0], left);
    test::requireOk(flat.status);
    CHECK(flat.startLevel == 0.0);
    CHECK(flat.rise == Approx(3.2));

    const StairBuild raised = stairBuild(layout, 1.0);
    REQUIRE_FALSE(raised.steps.empty());
    double lowestPlan = 1e9;
    for (const StairStep& step : layout.steps) lowestPlan = std::min(lowestPlan, step.bottom);
    double lowestBuilt = 1e9;
    for (const StairStepBuild& step : raised.steps) lowestBuilt = std::min(lowestBuilt, step.bottom);
    CHECK(lowestBuilt == Approx(1.3 + lowestPlan));
}

TEST_CASE("an item in a raised room stands on its floor", "[core][levels][build]")
{
    Project p = twoRoomProject(0.0, 0.3);
    Item chair;
    chair.id = "i1";
    chair.asset = "chair";
    chair.x = 6.0;
    chair.y = 2.0;
    chair.size = {0.5, 0.5, 0.9};
    Item other = chair;
    other.id = "i2";
    other.x = 2.0;
    p.plan.floors[0].items = {chair, other};
    const BuildAssetSource assets = [](std::string_view id) -> std::optional<BuildAssetState> {
        if (id != "chair") return std::nullopt;
        return BuildAssetState{"C:/library/items/chair/chair.blend", false, "", {}, ItemSize{0.5, 0.5, 0.9}};
    };
    const BuildPlan plan = makeBuildPlan(p, assets);
    REQUIRE_FALSE(plan.floors.empty());
    double raisedZ = -1.0;
    double flatZ = -1.0;
    for (const ItemBuild& item : plan.floors[0].items) {
        if (item.id == "i1") raisedZ = item.location.z;
        if (item.id == "i2") flatZ = item.location.z;
    }
    CHECK(raisedZ == Approx(0.3));
    CHECK(flatZ == Approx(0.0));
}

TEST_CASE("a ceiling item hangs from the ceiling of its own room", "[core][levels][build]")
{
    Floor f = twoRooms(0.0, 0.3);
    Item lamp;
    lamp.id = "i1";
    lamp.asset = "lamp";
    lamp.x = 6.0;
    lamp.y = 2.0;
    lamp.size = {0.4, 0.4, 0.3};
    lamp.onCeiling = true;
    f.items = {lamp};
    CHECK(itemCeilingUnderside(f, f.items[0]) == Approx(2.7));
    CHECK(ceilingItemZ(f, f.items[0]) == Approx(2.4));
    f.items[0].x = 2.0;
    CHECK(itemCeilingUnderside(f, f.items[0]) == Approx(3.0));
}

TEST_CASE("the level step maker lists its kind only for a plan that uses levels", "[core][levels][build]")
{
    const PartMaker* found = nullptr;
    for (const PartMaker* maker : allPartMakers()) {
        if (maker->id() == "level_steps") found = maker;
    }
    REQUIRE(found != nullptr);
    CHECK_FALSE(found->listedFor(twoRoomProject(0.0, 0.0)));
    CHECK(found->listedFor(twoRoomProject(0.0, 0.3)));
}

TEST_CASE("the door steps take an asset and fall back to Plynth's steps", "[core][levels][partasset][build]")
{
    Project p = twoRoomProject(0.0, 0.3);
    CHECK(partAssetField(p.plan, "o1", "level_step") != nullptr);
    bool listed = false;
    for (const PartAssetRoleOf& role : partAssetRolesFor(p.plan, "o1")) listed = listed || role.role.role == "level_step";
    CHECK(listed);
    // An opening that joins no two levels offers no steps role.
    Project flat = twoRoomProject(0.0, 0.0);
    CHECK(partAssetField(flat.plan, "o1", "level_step") == nullptr);

    PartAsset asset;
    asset.id = "stone_steps";
    asset.size = {0.9, 0.3, 0.15};
    SetPartAssetCommand swap("o1", "level_step", asset);
    test::requireOk(swap.apply(p));
    REQUIRE(p.plan.floors[0].openings[0].stepsAsset);
    CHECK(p.plan.floors[0].openings[0].stepsAsset->id == "stone_steps");
    test::requirePlanValid(p.plan);

    const BuildAssetSource assets = [](std::string_view id) -> std::optional<BuildAssetState> {
        if (id != "stone_steps") return std::nullopt;
        return BuildAssetState{"C:/library/items/steps/steps.blend", false, "", {}, ItemSize{0.9, 0.3, 0.15}};
    };
    BuildPlan plan = makeBuildPlan(p, assets);
    CHECK(stepParts(plan).empty());
    REQUIRE_FALSE(plan.partAssets.empty());
    REQUIRE(plan.partAssets[0].size() == 1);
    CHECK(plan.partAssets[0][0].kind == "level_step");
    CHECK(plan.partAssets[0][0].part == "o1");

    plan = makeBuildPlan(p, {});
    CHECK(stepParts(plan).size() == 1);

    swap.undo(p);
    CHECK_FALSE(p.plan.floors[0].openings[0].stepsAsset);
    CHECK(stepParts(makeBuildPlan(p, assets)).size() == 1);
}

TEST_CASE("the steps asset is saved and read back", "[core][levels][partasset]")
{
    Project p = twoRoomProject(0.0, 0.3);
    PartAsset asset;
    asset.id = "stone_steps";
    asset.size = {0.9, 0.3, 0.15};
    p.plan.floors[0].openings[0].stepsAsset = asset;
    const Json json = planToJson(p.plan);
    CHECK(json["floors"][0]["openings"][0].contains("steps_asset"));
    CHECK(test::schemaProblem("plan.schema.json", nlohmann::json::parse(json.dump())).empty());
    const PlanRead back = planFromJson(json);
    test::requireOk(back.status);
    REQUIRE(back.plan.floors[0].openings[0].stepsAsset);
    CHECK(back.plan.floors[0].openings[0].stepsAsset->id == "stone_steps");
}

TEST_CASE("a light stands on the floor of its room", "[core][levels][build]")
{
    Floor f = twoRooms(0.0, 0.3);
    LightMarker lamp;
    lamp.id = "l1";
    lamp.x = 6.0;
    lamp.y = 2.0;
    lamp.z = 1.0;
    LightMarker other = lamp;
    other.id = "l2";
    other.x = 2.0;
    f.lights = {lamp, other};
    const std::vector<LightBuild> lights = floorLights(f, 0.0);
    REQUIRE(lights.size() == 2);
    CHECK(lights[0].location.z == Approx(1.3));
    CHECK(lights[1].location.z == Approx(1.0));
}

TEST_CASE("a column stands on its room's floor and reaches the room's ceiling", "[core][levels][columns]")
{
    Project p = twoRoomProject(0.0, 0.3);
    p.plan.floors[0].rooms[1].ceilingHeight = 2.4;
    Column inB;
    inB.id = "c1";
    inB.shape = "round";
    inB.x = 6.0;
    inB.y = 2.0;
    Column inA = inB;
    inA.id = "c2";
    inA.x = 2.0;
    p.plan.floors[0].columns = {inB, inA};
    const BuildPlan plan = makeBuildPlan(p, {});
    int found = 0;
    for (const BuildPart& part : plan.floorParts.at(0)) {
        if (part.kind != "column" || part.prisms.empty()) continue;
        ++found;
        if (part.id == "c1") {
            CHECK(part.prisms[0].bottom == Approx(0.3));
            CHECK(part.prisms[0].top == Approx(2.7));
        } else {
            CHECK(part.prisms[0].bottom == Approx(0.0));
            CHECK(part.prisms[0].top == Approx(3.0));
        }
    }
    CHECK(found == 2);
}

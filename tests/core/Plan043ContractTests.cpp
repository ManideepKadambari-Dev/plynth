#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/Columns.h>
#include <plynth/core/EaveLift.h>
#include <plynth/core/FloorVoids.h>
#include <plynth/core/Items.h>
#include <plynth/core/PartAssets.h>
#include <plynth/core/Plan.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/RoofCoverings.h>
#include <plynth/core/Roofs.h>
#include <plynth/core/commands/CeilingFixtureCommands.h>
#include <plynth/core/commands/DeleteCommands.h>
#include <plynth/core/commands/FloorCommands.h>
#include <plynth/core/commands/FloorVoidCommands.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>
#include <vector>

using namespace plynth;

namespace {

// A part asset with a look, sorted the way the format wants it.
PartAsset partAsset(const std::string& id)
{
    PartAsset a;
    a.id = id;
    a.size = ItemSize{0.5, 0.4, 2.0};
    a.materials = {{"Metal", "steel"}, {"Paint", "white_paint"}};
    a.hiddenParts = {"Lid"};
    return a;
}

// The plan file text as Plynth saves it.
std::string savedText(const Json& json)
{
    return json.dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
}

// Says whether a key appears anywhere in the JSON.
bool hasKey(const Json& j, const std::string& key)
{
    if (j.is_object()) {
        for (auto it = j.begin(); it != j.end(); ++it) {
            if (it.key() == key || hasKey(it.value(), key)) return true;
        }
    } else if (j.is_array()) {
        for (const Json& item : j) {
            if (hasKey(item, key)) return true;
        }
    }
    return false;
}

// The plan keys 0.4.3 adds that no older key shares.
const std::vector<std::string>& newPlanKeys()
{
    static const std::vector<std::string> keys = {"half_timber",      "member_width", "log",       "corner_asset",
                                                  "false_ceiling",    "cove_light",   "coffer_size", "interior_style",
                                                  "voids",            "railing_style", "railing_height", "ceiling_fixtures",
                                                  "edge_offset",      "eave_lift",    "eave_curve", "rafters"};
    return keys;
}

// The square project with a room and one of every plan 0.4.3 object, every asset field set.
Project projectWithEverything()
{
    Project p = test::squareProjectWithWalls();
    Floor& f = p.plan.floors[0];
    Room room;
    room.id = "r1";
    room.walls = {"w1", "w2", "w3", "w4"};
    FalseCeiling ceiling;
    ceiling.style = "cove";
    ceiling.drop = 0.4;
    ceiling.coveLight = false;
    ceiling.material = "white_paint";
    ceiling.asset = partAsset("ceiling");
    room.falseCeiling = ceiling;
    room.interiorStyle = "luxury";
    f.rooms.push_back(room);

    HalfTimber timber;
    timber.side = WallSide::Right;
    timber.pattern = "cross";
    timber.top = 2.5;
    timber.material = "oak";
    timber.asset = partAsset("bay_frame");
    f.walls[0].halfTimber = timber;

    LogWall log;
    log.profile = "square";
    log.notch = "dovetail";
    log.material = "pine";
    log.cornerAsset = partAsset("log_corner");
    f.walls[1].kind = WallKind::Log;
    f.walls[1].log = log;

    FloorVoid v;
    v.id = "vd1";
    v.outline = {{1.0, 1.0}, {2.0, 1.0}, {2.0, 2.0}, {1.0, 2.0}};
    v.toFloor = "f1";
    v.railingStyle = "posts_rails";
    v.railingMaterial = "steel";
    v.glassMaterial = "glass";
    v.postAsset = partAsset("void_post");
    v.panelAsset = partAsset("void_panel");
    f.voids.push_back(v);

    FixtureSet set;
    set.id = "cf1";
    set.room = "r1";
    set.layout = "point";
    set.count = 2;
    set.at = PlanXY{2.0, 2.0};
    set.power = 8.0;
    set.material = "brushed_steel";
    set.asset = partAsset("downlight");
    f.fixtures.push_back(set);

    p.plan.roof.type = "hip";
    p.plan.roof.eaveLift = 0.4;
    p.plan.roof.eaveCurve = 0.25;
    RoofCovering covering;
    covering.material = "thatch_straw";
    p.plan.roof.covering = covering;
    ExposedRafters rafters;
    rafters.tail = 0.1;
    rafters.material = "oak";
    rafters.asset = partAsset("rafter");
    p.plan.roof.rafters = rafters;
    p.plan.interiorStyle = "shack";
    return p;
}

}

TEST_CASE("plan 0.4.3 objects round trip through the plan file and fit the schema", "[core][plan][json][contract433]")
{
    const Project p = projectWithEverything();
    test::requireOk(checkPlan(p.plan));
    const Json json = planToJson(p.plan);
    CHECK(json["version"] == 18);
    CHECK(json["floors"][0]["walls"][1]["kind"] == "log");
    CHECK(json["floors"][0]["walls"][1]["log"].contains("corner_asset"));
    CHECK(json["floors"][0]["walls"][0]["half_timber"]["side"] == "right");
    CHECK(json["floors"][0]["rooms"][0]["false_ceiling"]["style"] == "cove");
    CHECK(json["floors"][0]["rooms"][0]["interior_style"] == "luxury");
    CHECK(json["floors"][0]["voids"][0]["id"] == "vd1");
    CHECK(json["floors"][0]["ceiling_fixtures"][0]["at"]["x"] == 2.0);
    CHECK(json["roof"]["eave_lift"] == 0.4);
    CHECK(json["roof"]["covering"]["type"] == "thatch");
    CHECK(json["roof"]["rafters"].contains("asset"));
    CHECK(json["interior_style"] == "shack");
    const std::string problem = test::schemaProblem("plan.schema.json", nlohmann::json::parse(json.dump()));
    INFO(problem);
    CHECK(problem.empty());
    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(read.plan == p.plan);
    CHECK(savedText(planToJson(read.plan)) == savedText(json));
}

TEST_CASE("a plan that uses none of the plan 0.4.3 keys writes none of them", "[core][plan][json][contract433]")
{
    const Project p = test::squareProjectWithWalls();
    const Json json = planToJson(p.plan);
    for (const std::string& key : newPlanKeys()) {
        INFO(key);
        CHECK_FALSE(hasKey(json, key));
    }
    CHECK_FALSE(json["roof"].contains("covering"));
    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(savedText(planToJson(read.plan)) == savedText(json));
}

TEST_CASE("eave_curve is written only with a lift, and a log grid only fits a log wall", "[core][plan][json][contract433]")
{
    Project p = test::squareProjectWithWalls();
    p.plan.roof.eaveCurve = 0.4;
    CHECK_FALSE(planToJson(p.plan)["roof"].contains("eave_curve"));
    p.plan.floors[0].walls[0].log = LogWall{};
    CHECK_FALSE(checkPlan(p.plan).ok());
    p.plan.floors[0].walls[0].kind = WallKind::Log;
    test::requireOk(checkPlan(p.plan));
    CHECK(wallKindFromName("log") == WallKind::Log);
    CHECK(wallKindName(WallKind::Log) == "log");
    CHECK_FALSE(isSolidWall(p.plan.floors[0].walls[0]));
    CHECK(wallBuildsOwnOpenings(p.plan.floors[0].walls[0]));
    CHECK_FALSE(wallBuildsOwnOpenings(p.plan.floors[0].walls[1]));
}

TEST_CASE("the plan reader refuses unknown keys in the plan 0.4.3 objects", "[core][plan][json][contract433]")
{
    const Json good = planToJson(projectWithEverything().plan);
    test::requireOk(planFromJson(good).status);
    for (const char* pointer : {"/floors/0/walls/0/half_timber", "/floors/0/walls/1/log", "/floors/0/rooms/0/false_ceiling",
                                "/floors/0/voids/0", "/floors/0/ceiling_fixtures/0", "/roof/covering", "/roof/rafters"}) {
        INFO(pointer);
        Json bad = good;
        bad[Json::json_pointer(pointer)]["surprise"] = 1;
        CHECK_FALSE(planFromJson(bad).status.ok());
    }
    Json badCount = good;
    badCount["floors"][0]["ceiling_fixtures"][0]["count"] = 1.5;
    CHECK_FALSE(planFromJson(badCount).status.ok());
}

TEST_CASE("every sample plan and project round trips byte for byte with no plan 0.4.3 key", "[core][plan][json][contract433]")
{
    const std::filesystem::path dir = std::filesystem::path(PLYNTH_SAMPLES_DIR) / "projects";
    std::size_t seen = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        const std::filesystem::path file = entry.path() / "plan.json";
        if (!std::filesystem::exists(file)) continue;
        INFO(file.string());
        const PlanRead read = planFromJson(Json::parse(test::readTextFile(file)));
        test::requireOk(read.status);
        const std::string first = savedText(planToJson(read.plan));
        for (const std::string& key : newPlanKeys()) {
            INFO(key);
            CHECK_FALSE(hasKey(Json::parse(first), key));
        }
        const PlanRead again = planFromJson(Json::parse(first));
        test::requireOk(again.status);
        CHECK(again.plan == read.plan);
        CHECK(savedText(planToJson(again.plan)) == first);

        const std::filesystem::path projectFile = entry.path() / "project.json";
        if (std::filesystem::exists(projectFile)) {
            const SettingsRead settings = settingsFromJson(Json::parse(test::readTextFile(projectFile)));
            test::requireOk(settings.status);
            const std::string written = savedText(settingsToJson(settings.settings));
            const SettingsRead settingsAgain = settingsFromJson(Json::parse(written));
            test::requireOk(settingsAgain.status);
            CHECK(savedText(settingsToJson(settingsAgain.settings)) == written);
        }
        ++seen;
    }
    CHECK(seen >= 3);
}

TEST_CASE("a plan 12 file saved by 0.4.2 opens as plan 13 and saves with only its version changed", "[core][plan][json][contract433]")
{
    const std::string text = test::readTextFile(std::filesystem::path(PLYNTH_FORMATS_DIR) / "plan.v12.json");
    const Json file = Json::parse(text);
    REQUIRE_FALSE(file["floors"][1]["bay_windows"].empty());
    REQUIRE(file.contains("ruin"));
    const PlanRead read = planFromJson(file);
    test::requireOk(read.status);
    CHECK(read.migrated);
    CHECK(read.fileVersion == 12);
    test::requireOk(checkPlan(read.plan));

    const std::string oldVersion = "\"version\": 12,";
    const std::size_t at = text.find(oldVersion);
    REQUIRE(at != std::string::npos);
    std::string expected = text;
    expected.replace(at, oldVersion.size(), "\"version\": 17,");
    CHECK(savedText(planToJson(read.plan)) == test::withoutRoomDressing(expected));
}

TEST_CASE("the build job of every sample is untouched by the plan 0.4.3 hooks", "[core][build][json][contract433]")
{
    const std::filesystem::path dir = std::filesystem::path(PLYNTH_SAMPLES_DIR) / "projects";
    std::size_t seen = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        const std::filesystem::path file = entry.path() / "plan.json";
        const std::filesystem::path projectFile = entry.path() / "project.json";
        if (!std::filesystem::exists(file) || !std::filesystem::exists(projectFile)) continue;
        INFO(file.string());
        Project p;
        const PlanRead read = planFromJson(Json::parse(test::readTextFile(file)));
        test::requireOk(read.status);
        const SettingsRead settings = settingsFromJson(Json::parse(test::readTextFile(projectFile)));
        test::requireOk(settings.status);
        p.plan = read.plan;
        p.settings = settings.settings;

        const std::vector<double> levels = floorElevations(p.plan);
        for (std::size_t i = 0; i < p.plan.floors.size(); ++i) {
            CHECK(floorVoidHoles(p.plan, i, levels) == FloorVoidHoles{});
            for (const RoofBuild& roof : floorRoofs(p.plan, i, levels).roofs) {
                CHECK(roof.covering.empty());
                CHECK(applyEaveLift(RoofInput{}, roof.faces) == roof.faces);
                CHECK(applyRoofCovering(RoofInput{}, roof.faces) == roof.faces);
            }
        }

        const BuildPlan plan = makeBuildPlan(p, {});
        test::TempDir tmp("plan043-job");
        const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
        for (const char* key : {"spot_lights", "rotation_x", "covering"}) {
            INFO(key);
            CHECK_FALSE(hasKey(job["params"]["floors"], key));
        }
        ++seen;
    }
    CHECK(seen >= 3);
}

TEST_CASE("the build job writes rotation_x and the roof covering only when set and fits the job schema", "[core][build][json][contract433]")
{
    Project p = test::squareProjectWithWalls();
    BuildPlan plan = makeBuildPlan(p, {});
    REQUIRE(plan.floors.size() == 1);
    REQUIRE(plan.partAssets.size() == 1);
    PartAssetPlacement placement;
    placement.part = "cl1";
    placement.kind = "column";
    placement.role = "column";
    placement.object = "f1_cl1_Column_01";
    placement.build.asset = "pillar";
    placement.build.scale = Vec3{1.0, 1.0, 1.0};
    placement.rotationX = 0.3;
    plan.partAssets[0].push_back(placement);
    placement.object = "f1_cl1_Column_02";
    placement.rotationX = 0.0;
    plan.partAssets[0].push_back(placement);
    if (plan.floors[0].roofs.empty()) {
        RoofBuild roof;
        roof.floor = "f1";
        roof.type = "flat";
        plan.floors[0].roofs.push_back(roof);
    }
    plan.floors[0].roofs[0].covering = "thatch";

    test::TempDir tmp("plan043-job-used");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    const Json& floor = job["params"]["floors"][0];
    CHECK(floor["part_assets"][0]["rotation_x"] == 0.3);
    CHECK_FALSE(floor["part_assets"][1].contains("rotation_x"));
    CHECK(floor["roofs"][0]["covering"] == "thatch");
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
    CHECK(test::schemaProblem("blender-job-part-assets.schema.json", nlohmann::json::parse(floor["part_assets"].dump())).empty());

    PartAssetTarget target;
    target.rotationX = 0.5;
    CHECK(target.rotationX == 0.5);
    PartOutput output;
    output.spots.push_back(SpotLight{"cf1", Vec3{1.0, -1.0, 2.6}, Vec3{0.0, 0.0, -1.0}, 8.0});
    CHECK(output.spots[0].angle == 60.0);
    Json spots = Json::object();
    spots["spot_lights"] = Json::array({Json{{"id", "cf1"}, {"position", {1.0, -1.0, 2.6}}, {"facing", {0.0, 0.0, -1.0}},
                                             {"power", 8.0}, {"angle", 60.0}, {"colour", {1.0, 0.9, 0.8}}}});
    CHECK(test::schemaProblem("blender-job-parts.schema.json", nlohmann::json::parse(spots.dump())).empty());
}

TEST_CASE("floor voids and fixture sets have ids, go with a delete and are copied with a floor", "[core][plan][commands][contract433]")
{
    Project p = projectWithEverything();
    CHECK(findFloorContaining(p.plan, "vd1") == &p.plan.floors[0]);
    CHECK(findFixtureSet(p.plan.floors[0], "cf1") != nullptr);
    CHECK(idInUse(p.plan, "vd1"));
    CHECK(idInUse(p.plan, "cf1"));
    const Id freshVoid = newId(p.plan, kFloorVoidIdPrefix);
    CHECK(freshVoid.rfind("vd", 0) == 0);
    CHECK_FALSE(idInUse(p.plan, freshVoid));

    const Plan before = p.plan;
    DeleteBuild named = makeDeleteCommand(p.plan, std::vector<Id>{"vd1", "cf1"});
    test::requireOk(named.status);
    CHECK(named.removes.voids == std::vector<Id>{"vd1"});
    CHECK(named.removes.fixtureSets == std::vector<Id>{"cf1"});
    test::requireOk(named.command->apply(p));
    CHECK(p.plan.floors[0].voids.empty());
    CHECK(p.plan.floors[0].fixtures.empty());
    named.command->undo(p);
    CHECK(p.plan == before);

    DeleteBuild withRoom = makeDeleteCommand(p.plan, std::vector<Id>{"r1"});
    test::requireOk(withRoom.status);
    CHECK(withRoom.removes.fixtureSets == std::vector<Id>{"cf1"});

    CopyFloorCommand copy("f1", 1, {}, false);
    test::requireOk(copy.apply(p));
    REQUIRE(p.plan.floors.size() == 2);
    const Floor& dst = p.plan.floors[1];
    REQUIRE(dst.voids.size() == 1);
    REQUIRE(dst.fixtures.size() == 1);
    CHECK(dst.voids[0].id != "vd1");
    CHECK_FALSE(dst.voids[0].toFloor.has_value());
    CHECK(findRoom(dst, dst.fixtures[0].room) != nullptr);
    CHECK(dst.fixtures[0].asset == p.plan.floors[0].fixtures[0].asset);
    CHECK(dst.walls[0].halfTimber == p.plan.floors[0].walls[0].halfTimber);
    test::requireOk(checkPlan(p.plan));
}

TEST_CASE("the floor void and fixture set commands add, change and undo", "[core][plan][commands][contract433]")
{
    Project p = projectWithEverything();
    // A void needs a floor below it, so the commands work on a copy of the floor put above it.
    CopyFloorCommand copy("f1", 1, {}, false);
    test::requireOk(copy.apply(p));
    REQUIRE(p.plan.floors.size() == 2);
    const Id upper = p.plan.floors[1].id;
    REQUIRE(p.plan.floors[1].voids.size() == 1);
    const Id copied = p.plan.floors[1].voids[0].id;
    FloorVoid v = p.plan.floors[0].voids[0];
    v.toFloor.reset();
    AddFloorVoidCommand add(upper, v);
    test::requireOk(add.apply(p));
    CHECK(add.newFloorVoidId().rfind("vd", 0) == 0);
    CHECK(p.plan.floors[1].voids.size() == 2);
    add.undo(p);
    CHECK(p.plan.floors[1].voids.size() == 1);

    v.railingHeight = 1.1;
    SetFloorVoidCommand set(copied, v);
    test::requireOk(set.apply(p));
    CHECK(p.plan.floors[1].voids[0].railingHeight == 1.1);
    set.undo(p);
    CHECK(p.plan.floors[1].voids[0].railingHeight == 1.0);

    FixtureSet fixtures = p.plan.floors[0].fixtures[0];
    AddFixtureSetCommand addSet("f1", fixtures);
    test::requireOk(addSet.apply(p));
    CHECK(p.plan.floors[0].fixtures.size() == 2);
    addSet.undo(p);
    fixtures.room = "r9";
    CHECK_FALSE(AddFixtureSetCommand("f1", fixtures).apply(p).ok());
    CHECK_FALSE(SetFixtureSetCommand("cf1", fixtures).apply(p).ok());
}

TEST_CASE("roomCeilingUnderside takes the false ceiling's drop off", "[core][plan][contract433]")
{
    const Project p = projectWithEverything();
    const Floor& f = p.plan.floors[0];
    CHECK(roomCeilingUnderside(f, f.rooms[0]) == f.ceilingHeight - 0.4);
    Room plain;
    CHECK(roomCeilingUnderside(f, plain) == f.ceilingHeight);
}

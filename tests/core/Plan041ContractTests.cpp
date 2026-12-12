#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BayWindows.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/Columns.h>
#include <plynth/core/CommandStack.h>
#include <plynth/core/CurtainWalls.h>
#include <plynth/core/LookSettings.h>
#include <plynth/core/PartAssets.h>
#include <plynth/core/Plan.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/QualityCheck.h>
#include <plynth/core/QualityTargets.h>
#include <plynth/core/RoundTowers.h>
#include <plynth/core/Ruins.h>
#include <plynth/core/SurfaceUvs.h>
#include <plynth/core/commands/DeleteCommands.h>
#include <plynth/core/commands/FloorCommands.h>
#include <plynth/core/commands/LookSettingsCommands.h>
#include <plynth/core/commands/PartAssetCommands.h>
#include <plynth/core/commands/WallCommands.h>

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

// The square project with one of every plan 0.4.1 object and every asset field set.
Project projectWithEverything()
{
    Project p = test::squareProjectWithWalls();
    Floor& f = p.plan.floors[0];

    CurtainGrid grid;
    grid.mullionSpacing = 1.2;
    grid.transomSpacing = 0.9;
    grid.mullionWidth = 0.06;
    grid.mullionDepth = 0.2;
    grid.frameMaterial = "steel";
    grid.glassMaterial = "glass";
    grid.mullionAsset = partAsset("mullion");
    grid.panelAsset = partAsset("pane");
    f.walls[3].kind = WallKind::Curtain;
    f.walls[3].curtain = grid;

    Opening o;
    o.id = "o1";
    o.wall = "w1";
    o.offset = 2.0;
    o.type = OpeningType::Window;
    o.corner = true;
    o.cornerPost = 0.1;
    o.cornerPostAsset = partAsset("corner_post");
    OpeningSurround surround;
    surround.profile = "square";
    surround.asset = partAsset("surround");
    o.surround = surround;
    f.openings.push_back(o);

    Column c;
    c.id = "cl1";
    c.x = 2.0;
    c.y = 2.0;
    c.asset = partAsset("column");
    f.columns.push_back(c);

    Pergola pg;
    pg.id = "pg1";
    pg.outline = {{0.0, 0.0}, {2.0, 0.0}, {2.0, 2.0}, {0.0, 2.0}};
    pg.asset = partAsset("pergola");
    pg.postAsset = partAsset("pergola_post");
    f.pergolas.push_back(pg);

    Awning a;
    a.id = "aw1";
    a.wall = "w1";
    a.asset = partAsset("awning");
    f.awnings.push_back(a);

    FacadeBand b;
    b.id = "bd1";
    b.kind = BandKind::Cornice;
    b.height = 2.8;
    b.walls = {"w1"};
    b.asset = partAsset("band");
    f.bands.push_back(b);

    LightWell w;
    w.id = "lw1";
    w.outline = {{5.0, 0.0}, {7.0, 0.0}, {7.0, 1.0}, {5.0, 1.0}};
    w.grating = true;
    w.gratingAsset = partAsset("grating");
    f.lightWells.push_back(w);

    BayWindow bay;
    bay.id = "bw1";
    bay.wall = "w2";
    bay.side = WallSide::Left;
    bay.offset = 2.0;
    bay.width = 2.0;
    bay.projection = 0.6;
    bay.shape = "bow";
    bay.angle = 30.0;
    bay.base = 0.3;
    bay.toFloor = "f1";
    bay.roofType = "flat";
    bay.roofPitch = 10.0;
    bay.material = "plaster";
    bay.roofMaterial = "slate";
    bay.frameMaterial = "steel";
    bay.asset = partAsset("bay");
    f.bayWindows.push_back(bay);

    FacadeFrame frame;
    frame.id = "fr1";
    frame.wall = "w1";
    frame.start = 0.5;
    frame.end = 2.0;
    frame.fromFloor = f.id;
    frame.toFloor = f.id;
    frame.asset = partAsset("frame");
    p.plan.frames.push_back(frame);

    StairCore core;
    core.id = "sk1";
    core.outline = {{6.0, 2.0}, {8.0, 2.0}, {8.0, 4.0}, {6.0, 4.0}};
    core.fromFloor = f.id;
    core.toFloor = f.id;
    core.kind = CoreKind::Lift;
    core.pitDepth = 1.5;
    core.overrun = 2.0;
    core.car = false;
    core.liftDoorAsset = partAsset("lift_door");
    core.carAsset = partAsset("car");
    p.plan.stairCores.push_back(core);

    Ruin ruin;
    ruin.seed = 7;
    ruin.amount = 0.8;
    ruin.roofs = false;
    ruin.glass = false;
    ruin.rubble = true;
    ruin.rubbleAsset = partAsset("rubble");
    p.plan.ruin = ruin;

    SurfaceUv first;
    first.slot = "Floor_r2";
    first.offsetU = 0.25;
    first.offsetV = -0.5;
    first.rotation = 45.0;
    SurfaceUv second;
    second.slot = "Wall_w3_Left";
    second.tileSize = 0.6;
    p.plan.surfaceUvs = {first, second};
    return p;
}

// True when the key appears anywhere in the JSON.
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

const std::vector<std::string>& newPlanKeys()
{
    static const std::vector<std::string> keys = {
        "curtain",     "mullion_asset",     "panel_asset", "corner",    "corner_post", "corner_post_asset", "asset",
        "post_asset",  "grating_asset",     "lift_door_asset", "car_asset", "rubble_asset", "bay_windows", "pit_depth",
        "overrun",     "car",               "ruin",        "surface_uvs"};
    return keys;
}

}

TEST_CASE("plan 0.4.1 objects and part assets round trip through the plan file and fit the schema", "[core][plan][json][plan041]")
{
    const Project p = projectWithEverything();
    test::requireOk(checkPlan(p.plan));
    const Json json = planToJson(p.plan);
    CHECK(json["version"] == 17);
    CHECK(json["floors"][0]["walls"][3]["kind"] == "curtain");
    CHECK(json["floors"][0]["walls"][3].contains("curtain"));
    CHECK(json["floors"][0]["openings"][0]["corner"] == true);
    CHECK(json["floors"][0]["openings"][0].contains("corner_post_asset"));
    CHECK(json["floors"][0]["openings"][0]["surround"].contains("asset"));
    CHECK(json["floors"][0].contains("bay_windows"));
    CHECK(json["stair_cores"][0]["kind"] == "lift");
    CHECK(json.contains("ruin"));
    CHECK(json["surface_uvs"].size() == 2);
    CHECK(json["surface_uvs"][0]["offset"] == Json::array({0.25, -0.5}));
    CHECK(test::schemaProblem("plan.schema.json", nlohmann::json::parse(json.dump())).empty());
    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(read.plan == p.plan);
    CHECK(planToJson(read.plan) == json);
}

TEST_CASE("a plan that uses none of the plan 0.4.1 keys writes none of them", "[core][plan][json][plan041]")
{
    const Project p = test::squareProjectWithWalls();
    const Json json = planToJson(p.plan);
    for (const std::string& key : newPlanKeys()) {
        INFO(key);
        CHECK_FALSE(hasKey(json, key));
    }
    CHECK(json["version"] == 17);
    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(planToJson(read.plan).dump() == json.dump());
}

TEST_CASE("every sample plan reads and writes without a plan 0.4.1 key", "[core][plan][json][plan041]")
{
    const std::filesystem::path dir = std::filesystem::path(PLYNTH_SAMPLES_DIR) / "projects";
    std::size_t seen = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        const std::filesystem::path file = entry.path() / "plan.json";
        if (!std::filesystem::exists(file)) continue;
        const Json original = Json::parse(test::readTextFile(file));
        const PlanRead read = planFromJson(original);
        INFO(file.string());
        test::requireOk(read.status);
        const Json written = planToJson(read.plan);
        for (const std::string& key : {"curtain", "bay_windows", "ruin", "surface_uvs", "corner", "corner_post", "pit_depth"}) {
            INFO(key);
            CHECK(hasKey(written, key) == hasKey(original, key));
        }
        if (read.fileVersion == 11) {
            Json expected = original;
            expected["version"] = kPlanFormatVersion;
            for (Json& floor : expected["floors"])
                if (floor.contains("rooms"))
                    for (Json& room : floor["rooms"]) room.erase("dressing");
            CHECK(written == expected);
        }
        ++seen;
    }
    CHECK(seen >= 3);
}

TEST_CASE("the plan reader refuses bad plan 0.4.1 values and unknown keys", "[core][plan][json][plan041]")
{
    const Json good = planToJson(projectWithEverything().plan);
    test::requireOk(planFromJson(good).status);
    {
        Json j = good;
        j["floors"][0]["walls"][3]["kind"] = "glass";
        CHECK_FALSE(planFromJson(j).status.ok());
    }
    {
        Json j = good;
        j["floors"][0]["walls"][3]["curtain"]["colour"] = "red";
        CHECK_FALSE(planFromJson(j).status.ok());
    }
    {
        Json j = good;
        j["floors"][0]["columns"][0]["asset"]["size"]["width"] = 0.0;
        CHECK_FALSE(planFromJson(j).status.ok());
    }
    {
        Json j = good;
        j["floors"][0]["columns"][0]["asset"]["id"] = "bad id";
        CHECK_FALSE(planFromJson(j).status.ok());
    }
    {
        Json j = good;
        j["floors"][0]["columns"][0]["asset"].erase("size");
        CHECK_FALSE(planFromJson(j).status.ok());
    }
    {
        Json j = good;
        j["floors"][0]["columns"][0]["asset"]["materials"] = Json::array(
            {Json{{"slot", "B"}, {"material", "steel"}}, Json{{"slot", "A"}, {"material", "steel"}}});
        CHECK_FALSE(planFromJson(j).status.ok());
    }
    {
        Json j = good;
        j["floors"][0]["bay_windows"][0]["side"] = "up";
        CHECK_FALSE(planFromJson(j).status.ok());
    }
    {
        Json j = good;
        j["floors"][0]["bay_windows"][0]["id"] = "cl1";
        CHECK_FALSE(planFromJson(j).status.ok());
    }
    {
        Json j = good;
        j["stair_cores"][0]["kind"] = "escalator";
        CHECK_FALSE(planFromJson(j).status.ok());
    }
    {
        Json j = good;
        j["ruin"]["seed"] = 1.5;
        CHECK_FALSE(planFromJson(j).status.ok());
    }
    {
        Json j = good;
        j["ruin"]["extra"] = 1;
        CHECK_FALSE(planFromJson(j).status.ok());
    }
    {
        Json j = good;
        j["surface_uvs"][0]["offset"] = Json::array({1.0});
        CHECK_FALSE(planFromJson(j).status.ok());
    }
}

TEST_CASE("checkPartAssetValues and checkPlan refuse a bad asset", "[core][plan][plan041]")
{
    CHECK(checkPartAssetValues(partAsset("tree"), "/x").ok());
    PartAsset a = partAsset("tree");
    a.size.height = 0.0;
    CHECK_FALSE(checkPartAssetValues(a, "/x").ok());
    a = partAsset("tree");
    a.id = "no good";
    CHECK_FALSE(checkPartAssetValues(a, "/x").ok());
    a = partAsset("tree");
    a.hiddenParts = {"b", "a"};
    CHECK_FALSE(checkPartAssetValues(a, "/x").ok());

    Project p = projectWithEverything();
    p.plan.floors[0].columns[0].asset->size.depth = -1.0;
    const Status s = checkPlan(p.plan);
    CHECK_FALSE(s.ok());
    CHECK(s.where == "/floors/0/columns/0/asset/size/depth");
    p = projectWithEverything();
    p.plan.ruin->rubbleAsset->id.clear();
    CHECK_FALSE(checkPlan(p.plan).ok());
}

TEST_CASE("project settings write quality_target and look only when used", "[core][project][json][plan041]")
{
    const Project fresh = makeNewProject();
    const Json plain = settingsToJson(fresh.settings);
    CHECK_FALSE(plain.contains("quality_target"));
    CHECK_FALSE(plain.contains("look"));
    CHECK(plain["version"] == 9);
    const SettingsRead plainRead = settingsFromJson(plain);
    test::requireOk(plainRead.status);
    CHECK(plainRead.settings.qualityTarget == "full");
    CHECK(settingsToJson(plainRead.settings).dump() == plain.dump());

    ProjectSettings s = fresh.settings;
    s.qualityTarget = "mobile";
    Weathering w;
    w.amount = 0.7;
    w.dirtHeight = 0.9;
    w.streaks = false;
    s.look.weathering = w;
    s.look.bevel = 0.01;
    s.look.weightedNormals = true;
    s.look.tilingBreakup = true;
    const Json json = settingsToJson(s);
    CHECK(json["version"] == 9);
    CHECK(json["quality_target"] == "mobile");
    CHECK(json["look"]["weathering"]["dirt_height"] == 0.9);
    CHECK(test::schemaProblem("project.schema.json", nlohmann::json::parse(json.dump())).empty());
    const SettingsRead read = settingsFromJson(json);
    test::requireOk(read.status);
    CHECK(read.settings == s);
    CHECK(settingsToJson(read.settings) == json);

    ProjectSettings lookOnly = fresh.settings;
    lookOnly.look.weightedNormals = true;
    const Json lookJson = settingsToJson(lookOnly);
    CHECK_FALSE(lookJson.contains("quality_target"));
    CHECK(lookJson["look"]["weathering"].is_null());
    CHECK(lookJson["look"]["bevel"].is_null());
    CHECK(settingsFromJson(lookJson).settings == lookOnly);
}

TEST_CASE("the project reader refuses a bad quality target and unknown look keys", "[core][project][json][plan041]")
{
    const Json good = settingsToJson(makeNewProject().settings);
    {
        Json j = good;
        j["quality_target"] = "Mobile Phone";
        CHECK_FALSE(settingsFromJson(j).status.ok());
    }
    {
        Json j = good;
        j["quality_target"] = "";
        CHECK_FALSE(settingsFromJson(j).status.ok());
    }
    {
        Json j = good;
        j["look"] = Json{{"gloss", 1}};
        CHECK_FALSE(settingsFromJson(j).status.ok());
    }
    {
        Json j = good;
        j["look"] = Json{{"weathering", Json{{"amount", 0.5}, {"colour", "red"}}}};
        CHECK_FALSE(settingsFromJson(j).status.ok());
    }
}

TEST_CASE("every sample project reads and writes without a 0.4.1 key", "[core][project][json][plan041]")
{
    const std::filesystem::path dir = std::filesystem::path(PLYNTH_SAMPLES_DIR) / "projects";
    std::size_t seen = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        const std::filesystem::path file = entry.path() / "project.json";
        if (!std::filesystem::exists(file)) continue;
        const Json original = Json::parse(test::readTextFile(file));
        const SettingsRead read = settingsFromJson(original);
        INFO(file.string());
        test::requireOk(read.status);
        const Json written = settingsToJson(read.settings);
        CHECK_FALSE(written.contains("quality_target"));
        CHECK_FALSE(written.contains("look"));
        ++seen;
    }
    CHECK(seen >= 3);
}

TEST_CASE("ids of bay windows are found, taken and new ids avoid them", "[core][plan][plan041]")
{
    Project p = projectWithEverything();
    CHECK(findFloorContaining(p.plan, "bw1") == &p.plan.floors[0]);
    CHECK(findBayWindow(p.plan.floors[0], "bw1") != nullptr);
    CHECK(findBayWindow(p.plan.floors[0], "cl1") == nullptr);
    CHECK(idInUse(p.plan, "bw1"));
    const Id fresh = newId(p.plan, kBayWindowIdPrefix);
    CHECK(fresh.rfind("bw", 0) == 0);
    CHECK_FALSE(idInUse(p.plan, fresh));
    CHECK(wallKindFromName(wallKindName(WallKind::Curtain)) == WallKind::Curtain);
    CHECK(wallKindName(WallKind::Open) == "open");
    CHECK(wallKindName(WallKind::Solid) == "solid");
    CHECK(coreKindFromName(coreKindName(CoreKind::Lift)) == CoreKind::Lift);
    CHECK(coreKindFromName("stair") == CoreKind::Stair);
    CHECK_FALSE(coreKindFromName("escalator").has_value());
    CHECK_FALSE(isSolidWall(p.plan.floors[0].walls[3]));
}

TEST_CASE("deleting a bay window removes it and undo puts it back", "[core][plan][commands][plan041]")
{
    Project p = projectWithEverything();
    const Plan before = p.plan;
    DeleteBuild build = makeDeleteCommand(p.plan, std::vector<Id>{"bw1"});
    test::requireOk(build.status);
    CHECK(build.removes.bayWindows == std::vector<Id>{"bw1"});
    test::requireOk(build.command->apply(p));
    CHECK(p.plan.floors[0].bayWindows.empty());
    build.command->undo(p);
    CHECK(p.plan == before);
}

TEST_CASE("a bay window goes with its wall when the wall is deleted, a wall with a bay window cannot be removed alone", "[core][plan][commands][plan041]")
{
    Project p = projectWithEverything();
    CHECK_FALSE(RemoveWallCommand("w2").apply(p).ok());
    DeleteBuild build = makeDeleteCommand(p.plan, std::vector<Id>{"w2"});
    test::requireOk(build.status);
    CHECK(build.removes.bayWindows == std::vector<Id>{"bw1"});
    const Plan before = p.plan;
    test::requireOk(build.command->apply(p));
    CHECK(p.plan.floors[0].bayWindows.empty());
    build.command->undo(p);
    CHECK(p.plan == before);
}

TEST_CASE("copying a floor copies bay windows with new ids and mapped walls", "[core][plan][commands][plan041]")
{
    Project p = projectWithEverything();
    CopyFloorCommand copy("f1", 1, {}, false);
    test::requireOk(copy.apply(p));
    REQUIRE(p.plan.floors.size() == 2);
    const Floor& src = p.plan.floors[0];
    const Floor& dst = p.plan.floors[1];
    REQUIRE(dst.bayWindows.size() == 1);
    CHECK(dst.bayWindows[0].id != src.bayWindows[0].id);
    CHECK(dst.bayWindows[0].wall != "w2");
    CHECK(findWall(dst, dst.bayWindows[0].wall) != nullptr);
    CHECK_FALSE(dst.bayWindows[0].toFloor.has_value());
    CHECK(dst.bayWindows[0].asset == src.bayWindows[0].asset);
    CHECK(dst.columns[0].asset == src.columns[0].asset);
    CHECK(dst.walls[3].curtain == src.walls[3].curtain);
    CHECK(dst.openings[0].corner);
    CHECK(dst.openings[0].cornerPostAsset == src.openings[0].cornerPostAsset);
    test::requireOk(checkPlan(p.plan));
}

TEST_CASE("the build job has none of the 0.4.1 keys for a plan that uses none", "[core][build][json][plan041]")
{
    Project p = test::squareProjectWithWalls();
    p.plan.floors[0].openings.push_back(test::doorOn("w1", 2.0));
    p.plan.floors[0].openings[0].id = "o1";
    const BuildPlan plan = makeBuildPlan(p, {});
    REQUIRE(plan.partAssets.size() == plan.floors.size());
    REQUIRE(plan.wallBreaks.size() == plan.floors.size());
    test::TempDir tmp("plan041-job");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    for (const char* key : {"surface_uvs", "part_assets", "wall_breaks", "curve", "ruined"}) {
        INFO(key);
        CHECK_FALSE(hasKey(job["params"]["floors"], key));
    }
    CHECK_FALSE(job["params"].contains("look"));
    CHECK_FALSE(job["params"].contains("surface_uvs"));
}

TEST_CASE("the build job writes the 0.4.1 keys when they are used and fits the job schema", "[core][build][json][plan041]")
{
    Project p = test::squareProjectWithWalls();
    p.plan.floors[0].openings.push_back(test::doorOn("w1", 2.0));
    p.plan.floors[0].openings[0].id = "o1";
    p.settings.look.weightedNormals = true;
    Weathering weathering;
    p.settings.look.weathering = weathering;
    SurfaceUv uv;
    uv.slot = "Floor_r2";
    uv.offsetU = 0.5;
    uv.tileSize = 0.8;
    p.plan.surfaceUvs = {uv};

    BuildPlan plan = makeBuildPlan(p, {});
    REQUIRE(plan.floors.size() == 1);
    REQUIRE(plan.floors[0].openings.size() == 1);
    OpeningBuild& opening = plan.floors[0].openings[0];
    opening.curve = OpeningCurve{{1.0, 2.0}, 3.0};
    opening.ruined = true;
    opening.cornerStart = OpeningCorner{"o2", "p1", 0.5, 0.1, 0.12};

    PartAssetPlacement placement;
    placement.part = "cl1";
    placement.kind = "column";
    placement.role = "column";
    placement.object = "f1_cl1_Column_01";
    placement.build.asset = "pillar";
    placement.build.location = Vec3{1.0, -1.0, 0.0};
    placement.build.rotationZ = 0.5;
    placement.build.scale = Vec3{1.0, 1.0, 1.2};
    placement.materials = {{"Metal", "steel"}};
    placement.hiddenParts = {"Lid"};
    plan.partAssets[0].push_back(placement);
    WallBreak wallBreak;
    wallBreak.wall = "w1";
    wallBreak.right = {{0.0, 0.1, 2.0}, {1.0, 0.1, 2.5}, {1.0, 0.1, 3.0}};
    wallBreak.left = {{0.0, -0.1, 2.0}, {1.0, -0.1, 2.5}, {1.0, -0.1, 3.0}};
    plan.wallBreaks[0].push_back(wallBreak);

    test::TempDir tmp("plan041-job-used");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    const Json& params = job["params"];
    CHECK(params["look"]["weighted_normals"] == true);
    CHECK(params["look"]["bevel"].is_null());
    CHECK(params["look"]["weathering"]["amount"] == 0.5);
    CHECK(params["surface_uvs"][0]["slot"] == "Floor_r2");
    CHECK(params["surface_uvs"][0]["tile_size"] == 0.8);
    const Json& floor = params["floors"][0];
    CHECK(floor["part_assets"][0]["part"] == "cl1");
    CHECK(floor["part_assets"][0]["asset"] == "pillar");
    CHECK(floor["part_assets"][0]["materials"][0]["slot"] == "Metal");
    CHECK(floor["wall_breaks"][0]["wall"] == "w1");
    const Json& built = floor["openings"][0];
    CHECK(built["curve"]["radius"] == 3.0);
    CHECK(built["ruined"] == true);
    CHECK(built["corner"]["start"]["post"] == 0.12);
    CHECK(built["corner"]["end"].is_null());
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
    const std::string listProblem = test::schemaProblem("blender-job-part-assets.schema.json", nlohmann::json::parse(floor["part_assets"].dump()));
    INFO(listProblem);
    CHECK(listProblem.empty());
}

TEST_CASE("the 0.4.1 declarations exist and leave a plan that uses none unchanged", "[core][plan][plan041]")
{
    const Project p = test::squareProjectWithWalls();
    CHECK(withBayWindows(p) == p);
    CHECK(withRuins(p) == p);
    CHECK(checkCurtainGrid(CurtainGrid{}, "").ok());
    CHECK(checkLookSettings(LookSettings{}, "").ok());
    CHECK(checkRuin(Ruin{}, "").ok());
    SurfaceUv uv;
    uv.slot = "Floor_r2";
    CHECK(checkSurfaceUv(uv, "").ok());
    RoundTower tower;
    tower.fromFloor = p.plan.floors.front().id;
    tower.toFloor = tower.fromFloor;
    CHECK(checkRoundTower(tower, p.plan).ok());
    CHECK(ruinFloor(p, 0, floorElevations(p.plan)).breaks.empty());
    CHECK_FALSE(curtainLayout(CurtainGrid{}, 4.0, 3.0, {}).cells.empty());

    CHECK_FALSE(SetPartAssetCommand("cl1", "column", partAsset("pillar")).name().empty());
    CHECK_FALSE(SetPartAssetLookCommand("cl1", "column", {}, {}).name().empty());
    CHECK_FALSE(SetLookSettingsCommand(LookSettings{}).name().empty());
    CHECK_FALSE(SetQualityTargetCommand("full").name().empty());
    CHECK_FALSE(SetSurfaceUvCommand("Floor_r2", std::nullopt).name().empty());
    CHECK_FALSE(AddRoundTowerCommand(RoundTower{}).name().empty());

    QualityTarget target;
    target.id = "full";
    const QualityScore score = scoreExport(ExportReport{}, ExportMaterialSet{}, target);
    CHECK(score.target == "full");
    CHECK(qualityScoreToJson(score)["findings"].is_array());

    CHECK(partAssetField(p.plan, "cl1", "column") == nullptr);
    CHECK(partAssetHostFor(p.plan, "cl1") == nullptr);
}

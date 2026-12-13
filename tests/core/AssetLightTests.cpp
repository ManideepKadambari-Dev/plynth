#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/ExportAssembly.h>
#include <plynth/core/GameplayData.h>
#include <plynth/core/Items.h>
#include <plynth/core/LightOutput.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/catalog/AssetInfo.h>
#include <plynth/core/commands/ItemCommands.h>
#include <plynth/core/commands/LightCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// The square project with its inside as room r1 (ceiling 3 metres).
Project office()
{
    Project p = test::squareProjectWithWalls();
    Room room;
    room.id = "r1";
    room.walls = {"w1", "w2", "w3", "w4"};
    p.plan.floors[0].rooms.push_back(room);
    return p;
}

// A lamp whose bulb is 0.4 m above its pivot, shining down, with a glowing Bulb material.
AssetLight lampLight()
{
    AssetLight light;
    light.type = "spot";
    light.power = 12.0;
    light.angle = 50.0;
    light.colour = {1.0, 0.8, 0.6};
    light.offset = {0.0, 0.0, 0.4};
    light.bulbSlots = {"Bulb"};
    return light;
}

// A library with one lamp that carries a light and one table that does not.
BuildAssetSource lampLibrary(const AssetLight& light)
{
    return [light](std::string_view id) -> std::optional<BuildAssetState> {
        const std::filesystem::path path = "C:/library/items/lamp/asset.blend";
        if (id == "lamp") {
            BuildAssetState state{path, false, "", {}, ItemSize{0.3, 0.3, 0.5}};
            state.materialNames = {"Bulb", "Brass"};
            state.light = light;
            return state;
        }
        if (id == "table") return BuildAssetState{path, false, "", {}, ItemSize{1.0, 1.0, 0.7}};
        return std::nullopt;
    };
}

// A lamp item standing at (2, 2).
Item lampItem()
{
    Item item;
    item.id = "i1";
    item.asset = "lamp";
    item.x = 2.0;
    item.y = 2.0;
    item.size = {0.3, 0.3, 0.5};
    return item;
}

}

TEST_CASE("the light of an asset is checked", "[core][catalog][light]")
{
    CHECK(checkAssetLight(AssetLight{}).ok());
    AssetLight light;
    light.type = "laser";
    CHECK(checkAssetLight(light).code == ErrorCode::InvalidValue);
    light = AssetLight{};
    light.colour = {1.5, 0.0, 0.0};
    CHECK(checkAssetLight(light).code == ErrorCode::InvalidValue);
    light = AssetLight{};
    light.power = -1.0;
    CHECK(checkAssetLight(light).code == ErrorCode::InvalidValue);
    light = AssetLight{};
    light.angle = 0.0;
    CHECK(checkAssetLight(light).code == ErrorCode::InvalidValue);
    light = AssetLight{};
    light.facing = {0.0, 0.0, 0.0};
    CHECK(checkAssetLight(light).code == ErrorCode::InvalidValue);
    light = AssetLight{};
    light.bulbSlots = {"Bulb", "Bulb"};
    CHECK(checkAssetLight(light).code == ErrorCode::InvalidValue);
}

TEST_CASE("the light of an asset is written to info.json and read back", "[core][catalog][light]")
{
    test::TempDir tmp("asset-light");
    AssetInfo info;
    info.id = "lamp";
    info.name = "Lamp";
    info.source.kind = "local_file";
    info.source.reference = "lamp.obj";
    info.blenderVersion = "5.2.0";
    info.materials = {"Bulb", "Brass"};
    const std::filesystem::path file = tmp.path() / "info.json";

    REQUIRE(writeAssetInfo(file, info).ok());
    CHECK(test::readTextFile(file).find("\"light\"") == std::string::npos);
    CHECK_FALSE(readAssetInfo(file, "").info.light.has_value());

    info.light = lampLight();
    REQUIRE(writeAssetInfo(file, info).ok());
    const AssetInfoRead read = readAssetInfo(file, "");
    test::requireOk(read.status);
    REQUIRE(read.info.light.has_value());
    CHECK(*read.info.light == lampLight());
    CHECK(test::schemaProblem("asset-info.schema.json", nlohmann::json::parse(test::readTextFile(file))).empty());
}

TEST_CASE("an item of a lamp asset gets its light at the bulb and the bulb material glows", "[core][build][light]")
{
    Project p = office();
    p.plan.floors[0].items = {lampItem()};
    const BuildPlan plan = makeBuildPlan(p, lampLibrary(lampLight()));
    REQUIRE(plan.spotLights.size() == 1);
    REQUIRE(plan.spotLights[0].size() == 1);
    const SpotLight& spot = plan.spotLights[0][0];
    CHECK(spot.id == "i1");
    CHECK(spot.type == "spot");
    CHECK(spot.position.x == Approx(2.0));
    CHECK(spot.position.y == Approx(-2.0));
    CHECK(spot.position.z == Approx(0.4));
    CHECK(spot.facing.z == Approx(-1.0));
    CHECK(spot.power == Approx(blenderWatts(12.0 * kLumensPerWatt)));
    CHECK(spot.power == Approx(90.0));
    CHECK(spot.angle == 50.0);
    REQUIRE(plan.assets.size() == 1);
    REQUIRE(plan.assets[0].light.has_value());

    test::TempDir tmp("asset-light-job");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    const Json& asset = job["params"]["assets"][0];
    REQUIRE(asset.contains("glow"));
    CHECK(asset["glow"]["slots"][0] == "Bulb");
    CHECK(asset["glow"]["strength"] == 6.0);
    const Json& lights = job["params"]["floors"][0]["spot_lights"];
    REQUIRE(lights.size() == 1);
    CHECK_FALSE(lights[0].contains("type"));
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("the light of a lamp item turns and moves with the item and its tilt", "[core][build][light][tilt]")
{
    Project p = office();
    Item lamp = lampItem();
    lamp.rotation = 90.0;
    lamp.tiltX = 90.0;
    AssetLight light = lampLight();
    light.offset = {0.0, 0.0, 0.2};
    light.facing = {0.0, 0.0, -1.0};
    p.plan.floors[0].items = {lamp};
    const BuildPlan plan = makeBuildPlan(p, lampLibrary(light));
    REQUIRE(plan.spotLights[0].size() == 1);
    const ItemBuild& built = plan.floors[0].items.at(0);
    const SpotLight& spot = plan.spotLights[0][0];
    // The light keeps the offset from the item's origin turned the way the item is turned, and faces along the turned
    // direction. The item is tilted a quarter turn forward, so down becomes the item's front, which faces plan +x.
    CHECK(built.rotationX == Approx(1.5707963267948966));
    CHECK(std::hypot(spot.facing.x, spot.facing.y, spot.facing.z) == Approx(1.0));
    CHECK(spot.facing.z == Approx(0.0).margin(1e-9));
    CHECK(spot.position.z == Approx(built.location.z + 0.0).margin(0.25));
}

TEST_CASE("a point lamp asset gives a point light and a rect one gives a rect light", "[core][build][light]")
{
    Project p = office();
    p.plan.floors[0].items = {lampItem()};
    AssetLight point;
    point.type = "point";
    BuildPlan plan = makeBuildPlan(p, lampLibrary(point));
    REQUIRE(plan.spotLights[0].size() == 1);
    CHECK(plan.spotLights[0][0].type == "point");

    AssetLight rect;
    rect.type = "rect";
    rect.width = 0.6;
    rect.height = 0.3;
    plan = makeBuildPlan(p, lampLibrary(rect));
    REQUIRE(plan.spotLights[0].size() == 1);
    CHECK(plan.spotLights[0][0].type == "rect");
    CHECK(plan.spotLights[0][0].width == 0.6);

    test::TempDir tmp("asset-light-rect");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    const Json& entry = job["params"]["floors"][0]["spot_lights"][0];
    CHECK(entry["type"] == "rect");
    CHECK(entry["width"] == 0.6);
    CHECK(entry["height"] == 0.3);
    CHECK(test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump())).empty());
}

TEST_CASE("the gameplay data writes point and rect lights without a facing or angle where they have none", "[core][gameplay][light]")
{
    Project p = office();
    p.plan.floors[0].items = {lampItem()};
    AssetLight point;
    point.type = "point";
    const BuildPlan plan = makeBuildPlan(p, lampLibrary(point));
    std::vector<GameplayLight> lights = planSpotLights(p.plan, plan.spotLights);
    REQUIRE(lights.size() == 1);
    CHECK(lights[0].spot->type == "point");
    const Json json = gameplayToJson(gameplayData("Office", p.plan, plan.floors, lights));
    const Json& entry = json["lights"][0];
    CHECK(entry["kind"] == "point");
    CHECK_FALSE(entry.contains("facing"));
    CHECK_FALSE(entry.contains("angle"));
    CHECK(entry.contains("power"));
    CHECK(entry.contains("colour"));
    CHECK(test::schemaProblem("gameplay.schema.json", nlohmann::json::parse(json.dump())).empty());

    AssetLight rect;
    rect.type = "rect";
    const BuildPlan rectPlan = makeBuildPlan(p, lampLibrary(rect));
    lights = planSpotLights(p.plan, rectPlan.spotLights);
    const Json rectJson = gameplayToJson(gameplayData("Office", p.plan, rectPlan.floors, lights));
    CHECK(rectJson["lights"][0]["kind"] == "rect");
    CHECK(rectJson["lights"][0].contains("width"));
    CHECK(rectJson["lights"][0].contains("height"));
    CHECK(rectJson["lights"][0].contains("facing"));
    CHECK(test::schemaProblem("gameplay.schema.json", nlohmann::json::parse(rectJson.dump())).empty());
}

TEST_CASE("a light marker swapped for a lamp asset puts the asset's bulb at the marker and keeps the marker's light", "[core][build][light]")
{
    Project p = office();
    LightMarker marker;
    marker.id = "l1";
    marker.x = 2.0;
    marker.y = 2.0;
    marker.z = 1.5;
    marker.asset = "lamp";
    p.plan.floors[0].lights = {marker};
    test::requireOk(checkPlan(p.plan));

    AssetLight light = lampLight();
    const BuildPlan plan = makeBuildPlan(p, lampLibrary(light));
    REQUIRE(plan.floors[0].items.size() == 1);
    const ItemBuild& stand = plan.floors[0].items[0];
    CHECK(stand.id == "l1");
    CHECK(stand.asset == "lamp");
    CHECK(stand.location.x == Approx(2.0));
    CHECK(stand.location.y == Approx(-2.0));
    CHECK(stand.location.z == Approx(1.1));
    CHECK(plan.spotLights[0].empty());

    p.plan.floors[0].lights[0].asset.reset();
    const BuildPlan plain = makeBuildPlan(p, lampLibrary(light));
    CHECK(plain.floors[0].items.empty());
}

TEST_CASE("the light marker lamp asset commands set, clear, undo and refuse a bad name", "[core][light][commands]")
{
    Project p = office();
    LightMarker marker;
    marker.id = "l1";
    marker.x = 1.0;
    marker.y = 1.0;
    marker.z = 2.0;
    p.plan.floors[0].lights = {marker};

    SetLightAssetCommand swap("l1", std::string("desk_lamp"));
    test::requireOk(swap.apply(p));
    CHECK(findLight(p.plan.floors[0], "l1")->asset == std::optional<std::string>("desk_lamp"));
    CHECK(swap.changes() == Change::Lights);
    swap.undo(p);
    CHECK_FALSE(findLight(p.plan.floors[0], "l1")->asset.has_value());

    SetLightAssetCommand bad("l1", std::string("bad name"));
    CHECK(bad.apply(p).code == ErrorCode::InvalidValue);
    SetLightAssetCommand unknown("l9", std::string("desk_lamp"));
    CHECK(unknown.apply(p).code == ErrorCode::NotFound);

    const nlohmann::ordered_json json = planToJson(p.plan);
    CHECK_FALSE(json["floors"][0]["lights"][0].contains("asset"));
    p.plan.floors[0].lights[0].asset = "desk_lamp";
    const nlohmann::ordered_json withAsset = planToJson(p.plan);
    CHECK(withAsset["floors"][0]["lights"][0]["asset"] == "desk_lamp");
    const PlanRead read = planFromJson(withAsset);
    test::requireOk(read.status);
    CHECK(read.plan == p.plan);
}

TEST_CASE("the glowing face of a downlight is its own slot", "[core][build][light]")
{
    Project p = office();
    FixtureSet set;
    set.id = "cf1";
    set.room = "r1";
    set.kind = "downlight";
    set.layout = "point";
    set.at = PlanXY{2.0, 2.0};
    p.plan.floors[0].fixtures = {set};
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = nullptr;
    for (const BuildPart& candidate : plan.floorParts.at(0)) {
        if (candidate.id == "cf1") part = &candidate;
    }
    REQUIRE(part != nullptr);
    REQUIRE(part->prisms.size() == 2);
    CHECK(part->prisms[1].slot == "Light_Bulb");
    CHECK(part->prisms[0].slot != "Light_Bulb");
}

TEST_CASE("the assembly gives a lamp asset its own kind of light", "[core][assembly][light]")
{
    Project p = office();
    p.plan.floors[0].items = {lampItem()};

    AssetLight point = lampLight();
    point.type = "point";
    const ExportAssembly pointed = makeExportAssembly(ExportReport{}, nullptr, p, lampLibrary(point));
    const AssemblyComponent* found = nullptr;
    for (const AssemblyComponent& c : pointed.components) {
        if (c.kind == AssemblyComponentKind::Light && c.fixture == "i1") found = &c;
    }
    REQUIRE(found != nullptr);
    CHECK(found->light == AssemblyLightKind::Point);
    CHECK(found->transform.location.z == Approx(0.4));

    AssetLight rect = lampLight();
    rect.type = "rect";
    rect.width = 0.6;
    rect.height = 0.3;
    const ExportAssembly rectangular = makeExportAssembly(ExportReport{}, nullptr, p, lampLibrary(rect));
    found = nullptr;
    for (const AssemblyComponent& c : rectangular.components) {
        if (c.kind == AssemblyComponentKind::Light && c.fixture == "i1") found = &c;
    }
    REQUIRE(found != nullptr);
    CHECK(found->light == AssemblyLightKind::Rect);
    CHECK(found->rectSize[0] == Approx(0.6));
    CHECK(found->rectSize[1] == Approx(0.3));

    const ExportAssembly spot = makeExportAssembly(ExportReport{}, nullptr, p, lampLibrary(lampLight()));
    found = nullptr;
    for (const AssemblyComponent& c : spot.components) {
        if (c.kind == AssemblyComponentKind::Light && c.fixture == "i1") found = &c;
    }
    REQUIRE(found != nullptr);
    CHECK(found->light == AssemblyLightKind::Spot);
    CHECK(found->coneAngles[1] == Approx(25.0));
    // 12 LED watts are 1200 lm in the engine, the same as the light strips and fixtures count their watts.
    CHECK(found->intensityLm == Approx(assetLightLumens(12.0)));
    CHECK(found->intensityLm == Approx(1200.0));
}

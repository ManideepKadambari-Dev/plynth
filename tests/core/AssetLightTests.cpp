#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/Build.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/ExportAssembly.h>
#include <plynth/core/ExportMaterials.h>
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

#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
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
            state.lights = {light};
            state.glows = assetGlowLooks(state.lights, {}, std::nullopt);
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
    CHECK(test::readTextFile(file).find("\"lights\"") == std::string::npos);
    CHECK(readAssetInfo(file, "").info.lights.empty());

    AssetLight second = lampLight();
    second.type = "point";
    second.radius = 0.03;
    second.length = 0.6;
    info.lights = {lampLight(), second};
    info.glows = {AssetGlow{"Bulb", std::array<double, 3>{1.0, 0.0, 0.0}, 2500.0}};
    info.pieces = std::vector<AssetMaterialPieces>{{"Bulb", {AssetPiece{{0.0, 0.0, 0.4}, {0.06, 0.06, 0.08}, 0.012}}}};
    REQUIRE(writeAssetInfo(file, info).ok());
    const AssetInfoRead read = readAssetInfo(file, "");
    test::requireOk(read.status);
    REQUIRE(read.info.lights.size() == 2);
    CHECK(read.info.lights[0] == lampLight());
    CHECK(read.info.lights[1] == second);
    CHECK(read.info.glows == info.glows);
    CHECK(read.info.pieces == info.pieces);
    CHECK(test::schemaProblem("asset-info.schema.json", nlohmann::json::parse(test::readTextFile(file))).empty());
}

TEST_CASE("the one light of an older info.json is read as the asset's lights", "[core][catalog][light]")
{
    test::TempDir tmp("asset-light-old");
    AssetInfo info;
    info.id = "lamp";
    info.name = "Lamp";
    info.source.kind = "local_file";
    info.source.reference = "lamp.obj";
    info.blenderVersion = "5.2.0";
    info.materials = {"Bulb", "Brass"};
    info.lights = {lampLight()};
    const std::filesystem::path file = tmp.path() / "info.json";
    REQUIRE(writeAssetInfo(file, info).ok());
    nlohmann::json json = nlohmann::json::parse(test::readTextFile(file));
    json["light"] = json["lights"][0];
    json.erase("lights");
    CHECK(test::schemaProblem("asset-info.schema.json", json).empty());
    std::ofstream(file, std::ios::binary | std::ios::trunc) << json.dump(2);
    const AssetInfoRead read = readAssetInfo(file, "");
    test::requireOk(read.status);
    REQUIRE(read.info.lights.size() == 1);
    CHECK(read.info.lights[0] == lampLight());

    json["lights"] = nlohmann::json::array({json["light"]});
    std::ofstream(file, std::ios::binary | std::ios::trunc) << json.dump(2);
    CHECK(readAssetInfo(file, "").status.code == ErrorCode::BadFile);
}

TEST_CASE("a bulb size, glows and pieces are checked", "[core][catalog][light]")
{
    AssetLight light;
    light.radius = -0.1;
    CHECK(checkAssetLight(light).code == ErrorCode::InvalidValue);
    light = AssetLight{};
    light.length = 101.0;
    CHECK(checkAssetLight(light).code == ErrorCode::InvalidValue);
    CHECK(checkAssetGlows({AssetGlow{"Bulb", std::nullopt, 10.0}}).ok());
    CHECK(checkAssetGlows({AssetGlow{"Bulb", std::nullopt, -1.0}}).code == ErrorCode::InvalidValue);
    CHECK(checkAssetGlows({AssetGlow{"Bulb", std::nullopt, 1.0}, AssetGlow{"Bulb", std::nullopt, 2.0}}).code ==
          ErrorCode::InvalidValue);
    CHECK(checkAssetGlows({AssetGlow{"", std::nullopt, 1.0}}).code == ErrorCode::InvalidValue);
    CHECK(checkAssetPieces({{"Bulb", {AssetPiece{{0.0, 0.0, 0.0}, {-1.0, 0.0, 0.0}, 0.0}}}}).code == ErrorCode::InvalidValue);
    CHECK(checkAssetPieces({{"Bulb", std::vector<AssetPiece>(17)}}).code == ErrorCode::InvalidValue);
}

TEST_CASE("a light goes to each bulb of its slots, shaped by the bulb", "[core][catalog][light][bulbs]")
{
    // A pendant of three round bulbs, each a glass shell with a filament of its own material inside it.
    std::vector<AssetMaterialPieces> pieces;
    pieces.push_back({"Glass", {AssetPiece{{-0.3, 0.0, 0.5}, {0.08, 0.08, 0.1}, 0.02},
                                AssetPiece{{0.0, 0.0, 0.5}, {0.08, 0.08, 0.1}, 0.02},
                                AssetPiece{{0.3, 0.0, 0.5}, {0.08, 0.08, 0.1}, 0.02}}});
    pieces.push_back({"Filament", {AssetPiece{{0.0, 0.0, 0.5}, {0.01, 0.01, 0.03}, 0.0005}}});
    pieces.push_back({"Tube", {AssetPiece{{0.0, 0.1, 1.0}, {1.2, 0.03, 0.03}, 0.11}}});
    pieces.push_back({"Panel", {AssetPiece{{0.0, 0.0, 2.0}, {0.6, 0.3, 0.01}, 0.18}}});

    const std::vector<AssetPiece> bulbs = bulbPieces(pieces, {"Filament", "Glass"});
    REQUIRE(bulbs.size() == 3);
    CHECK(bulbs[1].centre[0] == Approx(0.0));
    CHECK(bulbs[1].area == Approx(0.0205));

    AssetLight light;
    light.power = 30.0;
    light.bulbSlots = {"Filament", "Glass"};
    const std::vector<AssetLight> lights = lightsAtBulbs(light, pieces, true);
    REQUIRE(lights.size() == 3);
    for (const AssetLight& one : lights) {
        CHECK(one.type == "point");
        CHECK(one.power == Approx(10.0));
        CHECK(one.offset[2] == Approx(0.5));
        CHECK(one.radius == Approx((0.08 + 0.08 + 0.1) / 6.0));
        CHECK(one.length == 0.0);
        CHECK(one.bulbSlots == light.bulbSlots);
    }
    CHECK(lights[0].offset[0] == Approx(-0.3));
    CHECK(lights[2].offset[0] == Approx(0.3));

    AssetLight tube;
    tube.bulbSlots = {"Tube"};
    const std::vector<AssetLight> tubes = lightsAtBulbs(tube, pieces, true);
    REQUIRE(tubes.size() == 1);
    CHECK(tubes[0].type == "point");
    CHECK(tubes[0].length == Approx(1.2));
    CHECK(tubes[0].radius == Approx(0.015));
    CHECK(tubes[0].facing == std::array<double, 3>{1.0, 0.0, 0.0});
    CHECK(tubes[0].offset == std::array<double, 3>{0.0, 0.1, 1.0});

    AssetLight panel;
    panel.bulbSlots = {"Panel"};
    const std::vector<AssetLight> panels = lightsAtBulbs(panel, pieces, true);
    REQUIRE(panels.size() == 1);
    CHECK(panels[0].type == "rect");
    CHECK(panels[0].width == Approx(0.6));
    CHECK(panels[0].height == Approx(0.3));
    CHECK(panels[0].facing == std::array<double, 3>{0.0, 0.0, -1.0});

    // A spot keeps its type and facing when the type is not chosen from the bulb.
    AssetLight spot;
    spot.type = "spot";
    spot.bulbSlots = {"Glass"};
    const std::vector<AssetLight> spots = lightsAtBulbs(spot, pieces, false);
    REQUIRE(spots.size() == 3);
    CHECK(spots[0].type == "spot");
    CHECK(spots[0].facing == spot.facing);
    CHECK(spots[0].radius > 0.0);

    // Slots that were not measured leave the light as it is.
    AssetLight unmeasured;
    unmeasured.bulbSlots = {"Shade"};
    const std::vector<AssetLight> same = lightsAtBulbs(unmeasured, pieces, true);
    REQUIRE(same.size() == 1);
    CHECK(same[0] == unmeasured);
}

TEST_CASE("a bulb glows as bright as its light over its area, or as its own glow says", "[core][catalog][light][glow]")
{
    AssetLight light;
    light.power = 12.0;
    light.colour = {1.0, 0.8, 0.6};
    light.bulbSlots = {"Bulb"};
    // Not measured: a bulb of the default area, as bright as the build made it before.
    std::vector<AssetGlowLook> looks = assetGlowLooks({light}, {}, std::nullopt);
    REQUIRE(looks.size() == 1);
    CHECK(looks[0].slot == "Bulb");
    CHECK(looks[0].colour == light.colour);
    CHECK(looks[0].nits == Approx(1200.0 / (3.141592653589793 * kDefaultBulbArea)));
    CHECK(glowBlenderStrength(looks[0].nits) == Approx(6.0));

    // Measured: 1200 lumens over 0.02 square metres.
    const std::vector<AssetMaterialPieces> pieces{{"Bulb", {AssetPiece{{0.0, 0.0, 0.4}, {0.1, 0.1, 0.1}, 0.02}}}};
    looks = assetGlowLooks({light}, {}, pieces);
    REQUIRE(looks.size() == 1);
    CHECK(looks[0].nits == Approx(1200.0 / (3.141592653589793 * 0.02)));

    // Two lights at the same slot add their light.
    AssetLight half = light;
    half.power = 6.0;
    looks = assetGlowLooks({half, half}, {}, pieces);
    REQUIRE(looks.size() == 1);
    CHECK(looks[0].nits == Approx(1200.0 / (3.141592653589793 * 0.02)));

    // A glow of its own: red tail lights at a set strength, and a slot no light lists that glows on its own.
    const std::vector<AssetGlow> glows{AssetGlow{"Bulb", std::array<double, 3>{1.0, 0.0, 0.0}, 500.0},
                                       AssetGlow{"Screen", std::nullopt, 80.0}};
    looks = assetGlowLooks({light}, glows, pieces);
    REQUIRE(looks.size() == 2);
    CHECK(looks[0].slot == "Bulb");
    CHECK(looks[0].colour == std::array<double, 3>{1.0, 0.0, 0.0});
    CHECK(looks[0].nits == 500.0);
    CHECK(looks[1].slot == "Screen");
    CHECK(looks[1].nits == 80.0);

    // A glow of 0 turns the slot off.
    looks = assetGlowLooks({light}, {AssetGlow{"Bulb", std::nullopt, 0.0}}, pieces);
    CHECK(looks.empty());
}

TEST_CASE("an asset with several lights gives each item every light, and the glow of each slot goes to the job", "[core][build][light]")
{
    Project p = office();
    p.plan.floors[0].items = {lampItem()};
    AssetLight left = lampLight();
    left.type = "point";
    left.offset = {-0.2, 0.0, 0.4};
    left.radius = 0.03;
    AssetLight right = left;
    right.offset = {0.2, 0.0, 0.4};
    right.colour = {1.0, 0.0, 0.0};
    right.bulbSlots = {"Brass"};
    const std::filesystem::path path = "C:/library/items/lamp/asset.blend";
    const BuildAssetSource library = [&](std::string_view id) -> std::optional<BuildAssetState> {
        if (id != "lamp") return std::nullopt;
        BuildAssetState state{path, false, "", {}, ItemSize{0.3, 0.3, 0.5}};
        state.materialNames = {"Bulb", "Brass"};
        state.lights = {left, right};
        state.glows = assetGlowLooks(state.lights, {}, std::nullopt);
        return state;
    };
    const BuildPlan plan = makeBuildPlan(p, library);
    REQUIRE(plan.spotLights[0].size() == 2);
    CHECK(plan.spotLights[0][0].position.x == Approx(1.8));
    CHECK(plan.spotLights[0][1].position.x == Approx(2.2));
    CHECK(plan.spotLights[0][0].radius == Approx(0.03));
    REQUIRE(plan.assets.size() == 1);
    REQUIRE(plan.assets[0].glows.size() == 2);

    test::TempDir tmp("asset-lights-job");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    const Json& glows = job["params"]["assets"][0]["glows"];
    REQUIRE(glows.size() == 2);
    CHECK(glows[0]["slot"] == "Brass");
    CHECK(glows[0]["colour"][1] == 0.0);
    CHECK(glows[1]["slot"] == "Bulb");
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());

    const ExportAssembly assembly = makeExportAssembly(ExportReport{}, nullptr, p, library);
    int found = 0;
    for (const AssemblyComponent& c : assembly.components) {
        if (c.kind != AssemblyComponentKind::Light || c.fixture != "i1") continue;
        ++found;
        CHECK(c.sourceRadius == Approx(0.03));
        CHECK(c.softSourceRadius == Approx(0.03));
        CHECK(c.sourceLength == 0.0);
    }
    CHECK(found == 2);
    const nlohmann::json written = nlohmann::json::parse(exportAssemblyToJson(assembly).dump());
    CHECK(test::schemaProblem("export-assembly.schema.json", written).empty());
    CHECK(written.dump().find("\"source_radius\":0.03") != std::string::npos);
}

TEST_CASE("a tube light points its length along the tube in the assembly", "[core][assembly][light]")
{
    Project p = office();
    p.plan.floors[0].items = {lampItem()};
    AssetLight tube = lampLight();
    tube.type = "point";
    tube.length = 1.2;
    tube.radius = 0.015;
    tube.facing = {0.0, 0.0, 1.0};
    const ExportAssembly assembly = makeExportAssembly(ExportReport{}, nullptr, p, lampLibrary(tube));
    const AssemblyComponent* found = nullptr;
    for (const AssemblyComponent& c : assembly.components) {
        if (c.kind == AssemblyComponentKind::Light && c.fixture == "i1") found = &c;
    }
    REQUIRE(found != nullptr);
    CHECK(found->light == AssemblyLightKind::Point);
    CHECK(found->sourceLength == Approx(1.2));
    REQUIRE(found->transform.rotation.has_value());
    CHECK(found->transform.rotation->y == Approx(-90.0));
}

TEST_CASE("the glow of a lamp's bulb in a library export is in nits and follows the lights", "[core][export][light][glow]")
{
    BuiltMaterial bulb;
    bulb.name = "Bulb";
    bulb.asset = "lamp";
    bulb.emissionColour = std::array<double, 3>{1.0, 0.8, 0.6};
    bulb.emissionStrength = 38000.0;
    bulb.glowFollowsLights = true;
    const ExportMaterialSet set = exportMaterialSet({bulb}, {}, {}, {}, "T_", std::nullopt);
    REQUIRE(set.materials.size() == 1);
    CHECK(set.materials[0].settings.emissiveStrength == Approx(38000.0));
    CHECK(set.materials[0].settings.emissiveFollowsLights);
    const nlohmann::json json = nlohmann::json::parse(exportMaterialsToJson(set, "Lamp").dump());
    CHECK(json["materials"][0]["settings"]["emissive"]["follows_lights"] == true);
    CHECK(test::schemaProblem("export-materials.schema.json", json).empty());

    // A glow that does not follow the lights stays in Blender's range.
    bulb.glowFollowsLights = false;
    const ExportMaterialSet plain = exportMaterialSet({bulb}, {}, {}, {}, "T_", std::nullopt);
    CHECK(plain.materials[0].settings.emissiveStrength == Approx(1000.0));
    const nlohmann::json plainJson = nlohmann::json::parse(exportMaterialsToJson(plain, "Lamp").dump());
    CHECK_FALSE(plainJson["materials"][0]["settings"]["emissive"].contains("follows_lights"));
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
    REQUIRE(plan.assets[0].glows.size() == 1);

    test::TempDir tmp("asset-light-job");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    const Json& asset = job["params"]["assets"][0];
    REQUIRE(asset.contains("glows"));
    CHECK(asset["glows"][0]["slot"] == "Bulb");
    CHECK(asset["glows"][0]["strength"].get<double>() == Approx(6.0));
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

TEST_CASE("a light marker swapped for a lamp asset puts the asset's bulb at the marker and gives the asset's light", "[core][build][light]")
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
    // Issue 291: the lamp's own light, a spot at its bulb, stands in for the marker's point light.
    REQUIRE(plan.spotLights[0].size() == 1);
    CHECK(plan.spotLights[0][0].id == "l1");
    CHECK(plan.spotLights[0][0].type == "spot");
    CHECK(plan.spotLights[0][0].position.z == Approx(1.5));
    for (const LightBuild& built : plan.finish[0].lights) CHECK(built.id != "l1");
    const ExportAssembly assembly = makeExportAssembly(ExportReport{}, nullptr, p, lampLibrary(light));
    int lights = 0;
    for (const AssemblyComponent& c : assembly.components) {
        if (c.kind == AssemblyComponentKind::Light) {
            ++lights;
            CHECK(c.light == AssemblyLightKind::Spot);
        }
    }
    CHECK(lights == 1);

    // A lamp that carries no light keeps the marker's own light.
    const BuildPlan dark = makeBuildPlan(p, [](std::string_view id) -> std::optional<BuildAssetState> {
        if (id != "lamp") return std::nullopt;
        return BuildAssetState{"C:/library/items/lamp/asset.blend", false, "", {}, ItemSize{0.3, 0.3, 0.5}};
    });
    CHECK(dark.spotLights[0].empty());
    bool kept = false;
    for (const LightBuild& built : dark.finish[0].lights) kept = kept || built.id == "l1";
    CHECK(kept);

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

#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BudgetChoices.h>
#include <plynth/core/ExportBudget.h>
#include <plynth/core/ExportBudgetReport.h>
#include <plynth/core/ExportJob.h>
#include <plynth/core/GameplayData.h>
#include <plynth/core/LightBudgetPlan.h>
#include <plynth/core/Project.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/QualityTargets.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <nlohmann/json.hpp>

#include <cmath>
#include <filesystem>
#include <functional>
#include <string>

using namespace plynth;
using Catch::Matchers::WithinAbs;
using plynth::test::schemaProblem;

namespace {

// Turns ordered JSON into the plain kind the validator takes.
nlohmann::json plain(const Json& j)
{
    return nlohmann::json::parse(j.dump());
}

// Checks a changed default budget.
Status checkChanged(const std::function<void(ExportBudget&)>& change)
{
    ExportBudget b;
    change(b);
    return checkExportBudget(b);
}

// A budget with every choice away from its defaults.
ExportBudget everyChoice()
{
    ExportBudget b;
    b.partTextures.sizes = {{"item", 1024}, {"stair", 512}};
    b.partTextures.heroMaterials = {"brick_red"};
    b.partTextures.streaming = true;
    b.lightBudget.enabled = true;
    b.lightBudget.shadows = false;
    b.lightBudget.fitRange = true;
    b.lightBudget.shadowLightsPerRoom = 2;
    b.lightBudget.perLight["l1"] = LightChoice{true, 8.0};
    b.lightBudget.perLight["l2"] = LightChoice{false, std::nullopt};
    b.lightBudget.perLight["ls1"] = LightChoice{std::nullopt, std::nullopt, LightRole::Task, true};
    b.cull.enabled = true;
    b.cull.distances = {{"tiny", 5.0}, {"medium", 0.0}};
    b.farProxy.enabled = true;
    b.farProxy.chosen = true;
    b.farProxy.textureSize = 2048;
    b.farProxy.triangles = 5000;
    b.farProxy.distance = 300.0;
    return b;
}

// A light of the gameplay data.
GameplayLight marker(const std::string& id, const std::string& room, Vec3 at)
{
    GameplayLight l;
    l.id = id;
    l.floor = "f1";
    l.room = room;
    l.position = at;
    return l;
}

// A spot light piece with watts.
GameplayLight spot(const std::string& id, const std::string& room, Vec3 at, double watts)
{
    GameplayLight l = marker(id, room, at);
    GameplaySpot s;
    s.power = watts;
    s.angle = 90.0;
    l.spot = s;
    return l;
}

// A room of 4 by 3 metres from the origin, 2.5 metres high.
GameplayRoom room(const std::string& id, double x0)
{
    GameplayRoom r;
    r.id = id;
    r.floor = "f1";
    r.floorZ = 0.0;
    r.ceilingZ = 2.5;
    r.boundsMin = {x0, 0.0, 0.0};
    r.boundsMax = {x0 + 4.0, 3.0, 2.5};
    return r;
}

}

TEST_CASE("the far version is on for Unreal sends unless a saved choice says off", "[core][budget][choices]")
{
    FarProxyBudget none;
    CHECK_FALSE(none.enabledFor(false));
    CHECK(none.enabledFor(true));
    Json written = farProxyBudgetToJson(none);
    CHECK(written.is_null());

    FarProxyBudget off;
    off.enabled = false;
    off.chosen = true;
    CHECK_FALSE(off.enabledFor(false));
    CHECK_FALSE(off.enabledFor(true));
    CHECK_FALSE(off.isDefault());
    written = farProxyBudgetToJson(off);
    REQUIRE(written.contains("enabled"));
    CHECK(written["enabled"] == false);
    FarProxyBudget back;
    REQUIRE(farProxyBudgetFromJson(written, back).ok());
    CHECK(back == off);

    FarProxyBudget on;
    on.enabled = true;
    on.chosen = true;
    CHECK(on.enabledFor(false));
    CHECK(on.enabledFor(true));

    // Tuned numbers without a saved on or off leave the choice open.
    FarProxyBudget tuned;
    tuned.triangles = 5000;
    written = farProxyBudgetToJson(tuned);
    CHECK_FALSE(written.contains("enabled"));
    REQUIRE(farProxyBudgetFromJson(written, back).ok());
    CHECK_FALSE(back.chosen);
    CHECK(back.enabledFor(true));
}

TEST_CASE("the choices are off by default and the default budget is unchanged", "[core][budget][choices]")
{
    const ExportBudget b;
    CHECK(b.partTextures.isDefault());
    CHECK(b.lightBudget.isDefault());
    CHECK(b.cull.isDefault());
    CHECK(b.farProxy.isDefault());
    CHECK(checkExportBudget(b).ok());
    CHECK(cullClasses(b.cull).empty());
    CHECK_FALSE(cullDistanceFor(b.cull, 0.1).has_value());
}

TEST_CASE("the choices refuse what is out of range with a sentence", "[core][budget][choices]")
{
    const auto refused = [](const std::function<void(ExportBudget&)>& change) {
        const Status s = checkChanged(change);
        CHECK(s.code == ErrorCode::InvalidValue);
        CHECK_FALSE(s.message.empty());
    };
    refused([](ExportBudget& b) { b.partTextures.sizes["lamp"] = 512; });
    refused([](ExportBudget& b) { b.partTextures.sizes["item"] = 1000; });
    refused([](ExportBudget& b) { b.partTextures.sizes["item"] = 64; });
    refused([](ExportBudget& b) { b.partTextures.sizes["item"] = 16384; });
    refused([](ExportBudget& b) { b.partTextures.heroMaterials = {""}; });
    refused([](ExportBudget& b) { b.lightBudget.shadowLightsPerRoom = -1; });
    refused([](ExportBudget& b) { b.lightBudget.shadowLightsPerRoom = 1001; });
    refused([](ExportBudget& b) { b.lightBudget.perLight["l1"].range = 0.1; });
    refused([](ExportBudget& b) { b.lightBudget.perLight["l1"].range = 501.0; });
    refused([](ExportBudget& b) { b.lightBudget.perLight[""] = LightChoice{true, std::nullopt}; });
    refused([](ExportBudget& b) { b.cull.distances["huge"] = 10.0; });
    refused([](ExportBudget& b) { b.cull.distances["tiny"] = 0.5; });
    refused([](ExportBudget& b) { b.cull.distances["tiny"] = 20000.0; });
    refused([](ExportBudget& b) { b.farProxy.textureSize = 1000; });
    refused([](ExportBudget& b) { b.farProxy.textureSize = 64; });
    refused([](ExportBudget& b) { b.farProxy.triangles = 50; });
    refused([](ExportBudget& b) { b.farProxy.triangles = 300000; });
    refused([](ExportBudget& b) { b.farProxy.distance = 5.0; });
    CHECK(checkChanged([](ExportBudget& b) { b.partTextures.sizes["part"] = 8192; }).ok());
    CHECK(checkChanged([](ExportBudget& b) { b.cull.distances["small"] = 0.0; }).ok());
    CHECK(checkChanged([](ExportBudget& b) { b.lightBudget.shadowLightsPerRoom = 0; }).ok());
    CHECK(checkExportBudget(everyChoice()).ok());
}

TEST_CASE("cull classes take the defaults and the user's distances", "[core][budget][choices]")
{
    CullBudget cull;
    cull.enabled = true;
    const std::vector<CullClass> defaults = cullClasses(cull);
    REQUIRE(defaults.size() == 3);
    CHECK(defaults[0].name == "tiny");
    CHECK_THAT(defaults[0].maxSide, WithinAbs(0.15, 1e-9));
    CHECK_THAT(defaults[0].distance, WithinAbs(10.0, 1e-9));
    CHECK(defaults[1].name == "small");
    CHECK_THAT(defaults[1].distance, WithinAbs(25.0, 1e-9));
    CHECK(defaults[2].name == "medium");
    CHECK_THAT(defaults[2].maxSide, WithinAbs(1.5, 1e-9));
    CHECK_THAT(defaults[2].distance, WithinAbs(60.0, 1e-9));

    CHECK_THAT(*cullDistanceFor(cull, 0.1), WithinAbs(10.0, 1e-9));
    CHECK_THAT(*cullDistanceFor(cull, 0.15), WithinAbs(10.0, 1e-9));
    CHECK_THAT(*cullDistanceFor(cull, 0.3), WithinAbs(25.0, 1e-9));
    CHECK_THAT(*cullDistanceFor(cull, 1.2), WithinAbs(60.0, 1e-9));
    CHECK_FALSE(cullDistanceFor(cull, 1.6).has_value());

    cull.distances = {{"small", 40.0}, {"medium", 0.0}};
    CHECK_THAT(*cullDistanceFor(cull, 0.3), WithinAbs(40.0, 1e-9));
    CHECK_THAT(*cullDistanceFor(cull, 0.05), WithinAbs(10.0, 1e-9));
    CHECK_FALSE(cullDistanceFor(cull, 1.2).has_value());

    cull.enabled = false;
    CHECK_FALSE(cullDistanceFor(cull, 0.05).has_value());
}

TEST_CASE("the choices round trip through project.json and match the schema", "[core][json][budget][choices]")
{
    ProjectSettings settings;
    settings.name = "Choices";
    settings.budget = everyChoice();
    const Json json = settingsToJson(settings);
    REQUIRE(json["budget"].contains("part_textures"));
    CHECK(json["budget"]["part_textures"]["sizes"]["item"] == 1024);
    CHECK(json["budget"]["part_textures"]["hero_materials"][0] == "brick_red");
    CHECK(json["budget"]["part_textures"]["streaming"] == true);
    CHECK(json["budget"]["light_budget"]["enabled"] == true);
    CHECK(json["budget"]["light_budget"]["shadow_lights_per_room"] == 2);
    CHECK(json["budget"]["light_budget"]["lights"]["l1"]["range"] == 8.0);
    CHECK(json["budget"]["light_budget"]["lights"]["l2"]["shadow"] == false);
    CHECK_FALSE(json["budget"]["light_budget"]["lights"]["l2"].contains("range"));
    CHECK(json["budget"]["light_budget"]["lights"]["ls1"]["role"] == "task");
    CHECK(json["budget"]["light_budget"]["lights"]["ls1"]["real_light"] == true);
    CHECK_FALSE(json["budget"]["light_budget"]["lights"]["ls1"].contains("shadow"));
    CHECK(json["budget"]["cull"]["distances"]["medium"] == 0.0);
    CHECK(json["budget"]["far_proxy"]["texture_size"] == 2048);
    CHECK(schemaProblem("project.schema.json", plain(json)) == "");

    const SettingsRead read = settingsFromJson(json);
    test::requireOk(read.status);
    CHECK(read.settings.budget == settings.budget);
    CHECK(settingsToJson(read.settings) == json);
}

TEST_CASE("a budget without choices writes none of their keys", "[core][json][budget][choices]")
{
    ProjectSettings settings;
    settings.name = "Plain";
    const Json json = settingsToJson(settings);
    for (const char* key : {"part_textures", "light_budget", "cull", "far_proxy"}) CHECK_FALSE(json["budget"].contains(key));

    // A choice put back to its defaults is left out again.
    settings.budget.cull.enabled = true;
    CHECK(settingsToJson(settings)["budget"].contains("cull"));
    settings.budget.cull.enabled = false;
    CHECK_FALSE(settingsToJson(settings)["budget"].contains("cull"));
}

TEST_CASE("a saved choice that is out of range or the wrong type is refused", "[core][json][budget][choices]")
{
    const auto read = [](const std::function<void(Json&)>& change) {
        ProjectSettings settings;
        settings.name = "Bad";
        Json json = settingsToJson(settings);
        change(json["budget"]);
        return settingsFromJson(json);
    };
    CHECK(read([](Json& b) { b["part_textures"] = Json{{"sizes", Json{{"item", 1000}}}}; }).status.code == ErrorCode::BadFile);
    CHECK(read([](Json& b) { b["part_textures"] = Json{{"sizes", Json{{"lamp", 512}}}}; }).status.code == ErrorCode::BadFile);
    CHECK(read([](Json& b) { b["part_textures"] = "yes"; }).status.code == ErrorCode::BadFile);
    CHECK(read([](Json& b) { b["light_budget"] = Json{{"enabled", "yes"}}; }).status.code == ErrorCode::BadFile);
    CHECK(read([](Json& b) { b["light_budget"] = Json{{"lights", Json{{"l1", Json{{"range", 0.01}}}}}}; }).status.code == ErrorCode::BadFile);
    CHECK(read([](Json& b) { b["light_budget"] = Json{{"lights", Json{{"l1", Json{{"role", "fill"}}}}}}; }).status.code == ErrorCode::BadFile);
    CHECK(read([](Json& b) { b["light_budget"] = Json{{"lights", Json{{"l1", Json{{"real_light", "yes"}}}}}}; }).status.code == ErrorCode::BadFile);
    CHECK(read([](Json& b) { b["cull"] = Json{{"distances", Json{{"tiny", 0.2}}}}; }).status.code == ErrorCode::BadFile);
    CHECK(read([](Json& b) { b["far_proxy"] = Json{{"triangles", 10}}; }).status.code == ErrorCode::BadFile);
    CHECK(read([](Json& b) { b["far_proxy"] = Json{{"enabled", true}, {"texture_size", 4096}}; }).status.ok());
}

TEST_CASE("the light budget is empty when off", "[core][budget][lights]")
{
    GameplayData data;
    data.rooms = {room("r1", 0.0)};
    data.lights = {marker("l1", "r1", {1.0, 1.0, 2.4})};
    const LightBudgetPlan plan = planLightBudget(data, LightBudget{});
    CHECK_FALSE(plan.enabled);
    CHECK(plan.lights.empty());
    CHECK(lightBudgetPlanToJob(plan).is_null());
    CHECK_FALSE(lightBudgetOutcome(plan).enabled);
    CHECK(lightBudgetOutcomeToJson(lightBudgetOutcome(plan)).is_null());
}

TEST_CASE("the light budget turns shadows off and fits each range to its room", "[core][budget][lights]")
{
    GameplayData data;
    data.rooms = {room("r1", 0.0)};
    data.lights = {marker("l1", "r1", {0.0, 0.0, 2.5}), marker("out", "", {50.0, 50.0, 2.0})};
    data.lights.back().room.reset();
    LightBudget budget;
    budget.enabled = true;
    const LightBudgetPlan plan = planLightBudget(data, budget);
    REQUIRE(plan.enabled);
    REQUIRE(plan.lights.size() == 2);
    const PlannedLight* inside = plan.find("l1");
    REQUIRE(inside);
    CHECK_FALSE(inside->shadow);
    REQUIRE(inside->range.has_value());
    CHECK(inside->fitted);
    // From the corner above the room's origin to the far bottom corner: sqrt(4 * 4 + 3 * 3 + 2.5 * 2.5).
    CHECK_THAT(*inside->range, WithinAbs(std::sqrt(16.0 + 9.0 + 6.25), 1e-9));
    const PlannedLight* outside = plan.find("out");
    REQUIRE(outside);
    CHECK_FALSE(outside->shadow);
    CHECK_FALSE(outside->range.has_value());
    CHECK_FALSE(outside->fitted);
    CHECK(plan.find("nothing") == nullptr);
    CHECK(plan.shadowLights() == 0);
    CHECK(plan.fittedRanges() == 1);

    budget.fitRange = false;
    CHECK_FALSE(planLightBudget(data, budget).find("l1")->range.has_value());
}

TEST_CASE("a light's own choice beats the project default", "[core][budget][lights]")
{
    GameplayData data;
    data.rooms = {room("r1", 0.0)};
    data.lights = {marker("l1", "r1", {1.0, 1.0, 2.4}), marker("l2", "r1", {2.0, 1.0, 2.4})};
    LightBudget budget;
    budget.enabled = true;
    budget.shadows = true;
    budget.perLight["l1"] = LightChoice{false, 7.5};
    LightBudgetPlan plan = planLightBudget(data, budget);
    CHECK_FALSE(plan.find("l1")->shadow);
    CHECK_THAT(*plan.find("l1")->range, WithinAbs(7.5, 1e-9));
    CHECK_FALSE(plan.find("l1")->fitted);
    CHECK(plan.find("l2")->shadow);
    CHECK(plan.shadowLights() == 1);
}

TEST_CASE("a room keeps its limit of shadow lights and lists the rest", "[core][budget][lights]")
{
    GameplayData data;
    data.rooms = {room("r1", 0.0), room("r2", 10.0)};
    data.lights = {spot("d1", "r1", {1.0, 1.0, 2.4}, 5.0), spot("d2", "r1", {2.0, 1.0, 2.4}, 20.0),
                   spot("d3", "r1", {3.0, 1.0, 2.4}, 10.0), marker("m1", "r1", {1.0, 2.0, 2.4}),
                   spot("e1", "r2", {11.0, 1.0, 2.4}, 5.0)};
    LightBudget budget;
    budget.enabled = true;
    budget.shadows = true;
    budget.shadowLightsPerRoom = 2;
    const LightBudgetPlan plan = planLightBudget(data, budget);
    // The marker first, then the strongest: m1 and d2 keep theirs; d3 and d1 lose them. Room r2 is under its limit.
    CHECK(plan.find("m1")->shadow);
    CHECK(plan.find("d2")->shadow);
    CHECK_FALSE(plan.find("d3")->shadow);
    CHECK(plan.find("d3")->lostShadow);
    CHECK_FALSE(plan.find("d1")->shadow);
    CHECK(plan.find("d1")->lostShadow);
    CHECK(plan.find("e1")->shadow);
    CHECK(plan.shadowLights() == 3);
    CHECK(plan.lostShadows() == 2);

    const LightBudgetOutcome outcome = lightBudgetOutcome(plan);
    CHECK(outcome.enabled);
    CHECK(outcome.lights == 5);
    CHECK(outcome.shadowLights == 3);
    REQUIRE(outcome.lost.size() == 2);
    CHECK(outcome.lost[0].light == "d1");
    CHECK(outcome.lost[0].room == "r1");

    budget.shadowLightsPerRoom = 0;
    CHECK(planLightBudget(data, budget).shadowLights() == 0);
    budget.shadowLightsPerRoom.reset();
    CHECK(planLightBudget(data, budget).lostShadows() == 0);
}

TEST_CASE("the pieces of one fixture set are one light with the widest range", "[core][budget][lights]")
{
    GameplayData data;
    data.rooms = {room("r1", 0.0)};
    data.lights = {spot("fx", "r1", {0.5, 0.5, 2.4}, 5.0), spot("fx", "r1", {2.0, 1.5, 2.4}, 5.0)};
    LightBudget budget;
    budget.enabled = true;
    budget.shadows = true;
    budget.shadowLightsPerRoom = 1;
    const LightBudgetPlan plan = planLightBudget(data, budget);
    REQUIRE(plan.lights.size() == 1);
    CHECK(plan.lights[0].shadow);
    CHECK_THAT(*plan.lights[0].range, WithinAbs(std::sqrt(3.5 * 3.5 + 2.5 * 2.5 + 2.4 * 2.4), 1e-9));
}

TEST_CASE("light roles: strips are accents, ceiling markers and fixture sets main, the rest task", "[core][budget][lights]")
{
    CHECK(lightRoleName(LightRole::Main) == "main");
    CHECK(lightRoleFromName("accent") == LightRole::Accent);
    CHECK_FALSE(lightRoleFromName("fill").has_value());

    GameplayLight ceiling = marker("l1", "r1", {1.0, 1.0, 2.4});
    CHECK(defaultLightRole(ceiling) == LightRole::Main);
    GameplayLight wall = ceiling;
    wall.kind = LightKind::Wall;
    CHECK(defaultLightRole(wall) == LightRole::Task);
    GameplayLight strip = ceiling;
    strip.strip = GameplayStrip{};
    CHECK(defaultLightRole(strip) == LightRole::Accent);
    CHECK(defaultLightRole(spot("cf1", "r1", {1.0, 1.0, 2.4}, 5.0)) == LightRole::Main);
    CHECK(defaultLightRole(spot("i4", "r1", {1.0, 1.0, 1.0}, 5.0)) == LightRole::Task);
}

TEST_CASE("the role a plan marker names is a light's default role", "[core][budget][lights]")
{
    GameplayLight wall = marker("l1", "r1", {1.0, 1.0, 1.8});
    wall.kind = LightKind::Wall;
    wall.role = LightRole::Accent;
    CHECK(defaultLightRole(wall) == LightRole::Accent);
    GameplayLight ceiling = marker("l2", "r1", {1.0, 1.0, 2.4});
    ceiling.role = LightRole::Task;
    CHECK(defaultLightRole(ceiling) == LightRole::Task);
}

TEST_CASE("an Unreal send makes accents glow only and lets the main light of each room cast shadows", "[core][budget][lights]")
{
    GameplayData data;
    data.rooms = {room("r1", 0.0), room("r2", 10.0)};
    GameplayLight wall = marker("w1", "r1", {0.2, 1.5, 1.8});
    wall.kind = LightKind::Wall;
    GameplayLight strip = marker("ls1", "r1", {2.0, 0.5, 2.4});
    strip.strip = GameplayStrip{{1.0, 0.5, 2.4}, {3.0, 0.5, 2.4}, {0.0, 0.0, 1.0}, 0.02, 45.0};
    GameplayLight porch = marker("o2", "", {-2.0, 1.0, 2.4});
    porch.room.reset();
    GameplayLight sconce = marker("o1", "", {-0.2, 1.0, 1.8});
    sconce.room.reset();
    sconce.kind = LightKind::Wall;
    data.lights = {marker("m1", "r1", {1.0, 1.0, 2.4}), marker("m2", "r1", {3.0, 1.0, 2.4}), wall, strip,
                   spot("d1", "r2", {11.0, 1.0, 2.4}, 20.0), spot("d2", "r2", {12.0, 1.0, 2.4}, 1.0), porch, sconce};
    LightRules rules;
    rules.unreal = true;
    const LightBudgetPlan plan = planLightBudget(data, LightBudget{}, rules);
    REQUIRE(plan.enabled);
    REQUIRE(plan.lights.size() == 8);
    // The strip is an accent: glow only, no shadow, no place in the room's limit.
    CHECK(plan.find("ls1")->role == LightRole::Accent);
    CHECK_FALSE(plan.find("ls1")->real);
    CHECK_FALSE(plan.find("ls1")->shadow);
    CHECK_FALSE(plan.find("ls1")->lostShadow);
    // One shadow in r1: the main lights come first, then by id; the second main and the wall light lose theirs.
    CHECK(plan.find("m1")->shadow);
    CHECK_FALSE(plan.find("m2")->shadow);
    CHECK(plan.find("m2")->lostShadow);
    CHECK(plan.find("w1")->real);
    CHECK_FALSE(plan.find("w1")->shadow);
    // r2 has no main light, so its strongest task light casts the shadow; a light below the floor never wants one.
    CHECK(plan.find("d1")->shadow);
    CHECK_FALSE(plan.find("d2")->shadow);
    CHECK_FALSE(plan.find("d2")->lostShadow);
    // Outside the rooms only main lights cast shadows.
    CHECK(plan.find("o2")->shadow);
    CHECK_FALSE(plan.find("o1")->shadow);
    // The link's rules are not the project budget: no range is fitted and nothing is reported.
    CHECK_FALSE(plan.find("m1")->range.has_value());

    rules.shadowsPerRoom = 2;
    CHECK(planLightBudget(data, LightBudget{}, rules).find("m2")->shadow);
    rules.shadowsPerRoom = 0;
    CHECK_FALSE(planLightBudget(data, LightBudget{}, rules).find("m1")->shadow);
    CHECK(planLightBudget(data, LightBudget{}, rules).find("o2")->shadow);

    // The old behaviour: every real light casts shadows with no limit; accents still glow only.
    rules.allShadows = true;
    const LightBudgetPlan all = planLightBudget(data, LightBudget{}, rules);
    CHECK(all.find("m2")->shadow);
    CHECK(all.find("w1")->shadow);
    CHECK(all.find("o1")->shadow);
    CHECK_FALSE(all.find("ls1")->real);

    // A light's own choices win: the strip gets a real light, the wall light a shadow, a main light a task role.
    rules = LightRules{true, 1, false};
    LightBudget own;
    own.perLight["ls1"] = LightChoice{std::nullopt, std::nullopt, std::nullopt, true};
    own.perLight["m2"] = LightChoice{std::nullopt, 3.0, LightRole::Accent, std::nullopt};
    own.perLight["o1"] = LightChoice{true, std::nullopt};
    const LightBudgetPlan chosen = planLightBudget(data, own, rules);
    CHECK(chosen.find("ls1")->real);
    CHECK_FALSE(chosen.find("ls1")->shadow);
    CHECK_FALSE(chosen.find("m2")->real);
    CHECK_FALSE(chosen.find("m2")->range.has_value());
    CHECK(chosen.find("o1")->shadow);

    // With the project budget on, its default and limit decide the shadows; the roles still make accents glow only.
    LightBudget project;
    project.enabled = true;
    project.shadows = true;
    const LightBudgetPlan budgeted = planLightBudget(data, project, rules);
    CHECK(budgeted.find("m2")->shadow);
    CHECK(budgeted.find("o1")->shadow);
    CHECK_FALSE(budgeted.find("ls1")->real);
    REQUIRE(budgeted.find("m1")->range.has_value());

    // Any other export keeps every light real.
    CHECK(planLightBudget(data, project).find("ls1")->real);
    CHECK(planLightBudget(data, project).find("ls1")->shadow);
    CHECK_FALSE(planLightBudget(data, LightBudget{}).enabled);
}

TEST_CASE("the gameplay file carries shadow and range only with a plan", "[core][budget][lights][schema]")
{
    GameplayData data;
    data.rooms = {room("r1", 0.0)};
    data.lights = {spot("d1", "r1", {1.0, 1.0, 2.4}, 5.0)};
    const Json before = gameplayToJson(data);
    CHECK_FALSE(before["lights"][0].contains("shadow"));
    LightBudget budget;
    budget.enabled = true;
    const LightBudgetPlan plan = planLightBudget(data, budget);
    const Json json = gameplayToJson(data, &plan);
    CHECK(json["lights"][0]["shadow"] == false);
    CHECK(json["lights"][0]["range"].get<double>() > 1.0);
    const LightBudgetPlan off;
    CHECK(gameplayToJson(data, &off) == before);
}

TEST_CASE("the light outcome round trips and a bad one is refused", "[core][budget][lights]")
{
    LightBudgetOutcome outcome;
    outcome.enabled = true;
    outcome.lights = 4;
    outcome.shadowLights = 1;
    outcome.fittedRanges = 3;
    outcome.lost = {{"d1", std::string("r1")}, {"d2", std::nullopt}};
    const Json json = lightBudgetOutcomeToJson(outcome);
    Status status;
    CHECK(lightBudgetOutcomeFromJson(json, status) == outcome);
    test::requireOk(status);
    Json broken = json;
    broken.erase("fitted_ranges");
    lightBudgetOutcomeFromJson(broken, status);
    CHECK(status.code == ErrorCode::BadFile);
    CHECK(lightBudgetOutcomeFromJson(Json(nullptr), status) == LightBudgetOutcome{});
    test::requireOk(status);
}

TEST_CASE("an export job carries each choice only when it is on", "[core][export][schema][budget][choices]")
{
    Project project = test::squareProjectWithWalls();
    project.settings.name = "Flat";
    ExportGroup group;
    group.id = "building";
    group.file = "Flat.fbx";
    const std::filesystem::path root = std::filesystem::temp_directory_path();

    ExportSettings plainSettings;
    const Json plainJob = makeExportJob(project, {group}, {}, ExportBuildState{}, plainSettings, root, root / "s", "export-1a2b3c4d", root / "r.json");
    CHECK(schemaProblem("blender-job.schema.json", plain(plainJob)) == "");
    const Json& plainParams = plainJob["params"];
    CHECK(plainParams["texture_budget"].size() == 3);
    for (const char* key : {"light_budget", "cull", "far_proxy"}) CHECK_FALSE(plainParams.contains(key));

    ExportSettings settings;
    settings.budget = everyChoice();
    GameplayData data;
    data.rooms = {room("r1", 0.0)};
    data.lights = {marker("l1", "r1", {1.0, 1.0, 2.4})};
    settings.lights = planLightBudget(data, settings.budget.lightBudget);
    const Json job = makeExportJob(project, {group}, {}, ExportBuildState{}, settings, root, root / "s", "export-1a2b3c4d", root / "r.json");
    INFO(schemaProblem("blender-job.schema.json", plain(job)));
    CHECK(schemaProblem("blender-job.schema.json", plain(job)) == "");
    const Json& params = job["params"];
    CHECK(params["texture_budget"]["part_max_size"]["item"] == 1024);
    CHECK(params["texture_budget"]["part_max_size"]["stair"] == 512);
    CHECK(params["texture_budget"]["hero_materials"][0] == "brick_red");
    CHECK(params["texture_budget"]["part_streaming"] == true);
    CHECK(params["light_budget"]["lights"]["l1"]["shadow"] == true);
    REQUIRE(params["cull"]["classes"].size() == 3);
    CHECK(params["cull"]["classes"][0]["name"] == "tiny");
    CHECK(params["cull"]["classes"][0]["distance"] == 5.0);
    CHECK(params["cull"]["classes"][2]["distance"] == 0.0);
    CHECK(params["far_proxy"]["file"] == "Flat_Far.fbx");
    CHECK(params["far_proxy"]["texture"] == "Flat_Far_BaseColor.png");
    CHECK(params["far_proxy"]["texture_size"] == 2048);
    CHECK(params["far_proxy"]["triangles"] == 5000);

    // The far version by default: plain exports leave it out, Unreal sends ask for it, a saved off stops both.
    ExportSettings unrealSettings;
    unrealSettings.profile = ExportProfile::Unreal;
    const Json unrealJob = makeExportJob(project, {group}, {}, ExportBuildState{}, unrealSettings, root, root / "s", "export-1a2b3c4d", root / "r.json");
    CHECK(schemaProblem("blender-job.schema.json", plain(unrealJob)) == "");
    REQUIRE(unrealJob["params"].contains("far_proxy"));
    CHECK(unrealJob["params"]["far_proxy"]["distance"] == kDefaultFarDistance);
    CHECK(unrealJob["params"]["far_proxy"]["triangles"] == kDefaultFarTriangles);
    unrealSettings.budget.farProxy.chosen = true;
    const Json unrealOff = makeExportJob(project, {group}, {}, ExportBuildState{}, unrealSettings, root, root / "s", "export-1a2b3c4d", root / "r.json");
    CHECK_FALSE(unrealOff["params"].contains("far_proxy"));
    ExportSettings plainOn;
    plainOn.budget.farProxy.enabled = true;
    plainOn.budget.farProxy.chosen = true;
    const Json plainOnJob = makeExportJob(project, {group}, {}, ExportBuildState{}, plainOn, root, root / "s", "export-1a2b3c4d", root / "r.json");
    CHECK(plainOnJob["params"].contains("far_proxy"));

    // Streaming needs a size to apply to: with no part sizes it is not sent.
    ExportSettings noSizes;
    noSizes.budget.partTextures.streaming = true;
    noSizes.budget.partTextures.heroMaterials = {"brick_red"};
    const Json noSizesJob = makeExportJob(project, {group}, {}, ExportBuildState{}, noSizes, root, root / "s", "export-1a2b3c4d", root / "r.json");
    CHECK_FALSE(noSizesJob["params"]["texture_budget"].contains("part_streaming"));
    CHECK(noSizesJob["params"]["texture_budget"].contains("hero_materials"));
}

TEST_CASE("the export report keeps the choices, the light outcome, the far version and the part kinds", "[core][export][budget][schema][choices]")
{
    ExportWorkerOutput out;
    out.written = true;
    ExportTextureOutput capped;
    capped.file = "T_Chair_BaseColor.png";
    capped.width = 1024;
    capped.height = 1024;
    capped.sourceWidth = 4096;
    capped.sourceHeight = 4096;
    capped.bytes = 1000;
    capped.partKind = "item";
    out.textureFiles = {capped};
    out.culledProps = 12;
    ExportFarOutput farResult;
    farResult.file = "Flat_Far.fbx";
    farResult.texture = "Flat_Far_BaseColor.png";
    farResult.textureSize = 1024;
    farResult.triangles = 2800;
    farResult.sourceTriangles = 90000;
    farResult.distance = 200.0;
    out.farOutput = farResult;

    ExportBudgetReport report = measureExportBudget(everyChoice(), out, nullptr);
    report.lightBudget.enabled = true;
    report.lightBudget.lights = 3;
    report.lightBudget.shadowLights = 1;
    report.lightBudget.fittedRanges = 2;
    report.lightBudget.lost = {{"d1", std::string("r1")}};
    CHECK(report.culledProps == 12);
    REQUIRE(report.farOutput.has_value());

    const Json json = exportBudgetToJson(report);
    CHECK(json["limits"]["part_textures"]["sizes"]["item"] == 1024);
    CHECK(json["limits"]["far_proxy"]["distance"] == 300.0);
    CHECK(json["textures"][0]["part_kind"] == "item");
    CHECK(json["culled_props"] == 12);
    CHECK(json["far_proxy"]["source_triangles"] == 90000);
    CHECK(json["light_budget"]["lost_shadows"][0]["light"] == "d1");

    Status status;
    const std::optional<ExportBudgetReport> back = exportBudgetFromJson(json, status);
    test::requireOk(status);
    REQUIRE(back);
    CHECK(*back == report);

    // A report of a default budget has none of these keys.
    const Json plainJson = exportBudgetToJson(measureExportBudget(ExportBudget{}, ExportWorkerOutput{}, nullptr));
    for (const char* key : {"light_budget", "culled_props", "far_proxy"}) CHECK_FALSE(plainJson.contains(key));
    for (const char* key : {"part_textures", "light_budget", "cull", "far_proxy"}) CHECK_FALSE(plainJson["limits"].contains(key));
}

TEST_CASE("readExportResult reads the far version, the cull distances and the part kinds", "[core][export][choices]")
{
    Json result = Json::parse(plynth::test::readTextFile(std::filesystem::path(PLYNTH_TEST_DATA_DIR) / "export" / "result-valid.json"));
    Json& output = result["output"];
    output["far_proxy"] = Json{{"file", "Flat_Far.fbx"}, {"texture", "Flat_Far_BaseColor.png"}, {"texture_size", 1024},
                               {"triangles", 2800}, {"source_triangles", 90000}, {"distance", 200.0}};
    output["culled_props"] = 7;
    CHECK(schemaProblem("blender-result.schema.json", plain(result)) == "");
    const ExportWorkerOutput read = readExportResult(result, "export-00000001");
    test::requireOk(read.header.status);
    REQUIRE(read.farOutput.has_value());
    CHECK(read.farOutput->triangles == 2800);
    CHECK(read.farOutput->texture == "Flat_Far_BaseColor.png");
    CHECK(read.culledProps == 7);

    output["far_proxy"]["file"] = "sub/Far.fbx";
    CHECK(readExportResult(result, "export-00000001").header.status.code == ErrorCode::BadFile);
}

TEST_CASE("picking a quality target keeps the budget choices", "[core][budget][choices][quality]")
{
    Project project;
    project.settings.budget = everyChoice();
    const ExportBudget choices = project.settings.budget;
    SetQualityTargetCommand command("console");
    test::requireOk(command.apply(project));
    CHECK(project.settings.budget.partTextures == choices.partTextures);
    CHECK(project.settings.budget.lightBudget == choices.lightBudget);
    CHECK(project.settings.budget.cull == choices.cull);
    CHECK(project.settings.budget.farProxy == choices.farProxy);
    CHECK(project.settings.budget.textureSize == 4096);
    command.undo(project);
    CHECK(project.settings.budget == choices);
}

TEST_CASE("a saved texture size for set dressing, removed in 0.6.0, is dropped when read", "[core][budget][choices]")
{
    PartTextureBudget read;
    const Json saved = Json::parse(R"({"sizes": {"item": 1024, "dressing": 512}})");
    test::requireOk(partTextureBudgetFromJson(saved, read));
    CHECK(read.sizes == std::map<std::string, int>{{"item", 1024}});
    CHECK_FALSE(isPartTextureKind("dressing"));
}

TEST_CASE("a project file of 0.5.5 with a dressing texture size still validates, opens and is saved without it", "[core][budget][choices]")
{
    ProjectSettings settings;
    settings.name = "Choices";
    settings.budget = everyChoice();
    Json json = settingsToJson(settings);
    json["budget"]["part_textures"]["sizes"]["dressing"] = 512;
    CHECK(schemaProblem("project.schema.json", plain(json)) == "");
    CHECK(json["version"] == 9);

    const SettingsRead read = settingsFromJson(json);
    test::requireOk(read.status);
    CHECK(read.settings.budget == settings.budget);
    const Json saved = settingsToJson(read.settings);
    CHECK_FALSE(saved["budget"]["part_textures"]["sizes"].contains("dressing"));
    CHECK(schemaProblem("project.schema.json", plain(saved)) == "");
    CHECK(saved["version"] == 9);
}

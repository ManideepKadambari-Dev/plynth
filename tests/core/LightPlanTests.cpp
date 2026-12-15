#include "PlanToolsFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildFinish.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/Export.h>
#include <plynth/core/ExportAssembly.h>
#include <plynth/core/IesProfiles.h>
#include <plynth/core/LightFixtures.h>
#include <plynth/core/LightOutput.h>
#include <plynth/core/LightPlan.h>
#include <plynth/core/Rooms.h>
#include <plynth/core/catalog/AssetLight.h>
#include <plynth/core/commands/LightPlanCommands.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using Catch::Matchers::WithinAbs;

namespace {

// The 5 by 4 room of roomProject as a room of a type, floor inside the walls from 0.1 to 4.9 across and 0.1 to 3.9 down.
Project typedRoom(const std::string& type)
{
    Project p = roomProject();
    p.plan.floors[0].rooms[0].type = type;
    return p;
}

// An item of an asset in room r1.
Item itemAt(const std::string& id, const std::string& asset, double x, double y, double width, double depth, double height,
            double rotation = 0.0)
{
    Item item;
    item.id = id;
    item.asset = asset;
    item.room = "r1";
    item.x = x;
    item.y = y;
    item.rotation = rotation;
    item.size = {width, depth, height};
    return item;
}

// Inputs that know the categories of the test assets.
LightPlanInputs inputsFor(std::map<std::string, std::vector<std::string>> categories, bool outside = false)
{
    LightPlanInputs inputs;
    inputs.outside = outside;
    inputs.categoriesOf = [categories](const std::string& asset) {
        const auto it = categories.find(asset);
        return it == categories.end() ? std::vector<std::string>{} : it->second;
    };
    return inputs;
}

// The planned lights of a fixture type.
std::vector<LightMarker> ofFixture(const std::vector<LightMarker>& lights, const std::string& fixture)
{
    std::vector<LightMarker> out;
    for (const LightMarker& l : lights) {
        if (l.fixture == fixture) out.push_back(l);
    }
    return out;
}

// The level of a light in a scene.
double levelIn(const LightMarker& light, const std::string& scene)
{
    for (const SceneLevel& s : light.scenes) {
        if (s.scene == scene) return s.level;
    }
    return -1.0;
}

// Plans one room.
std::vector<LightMarker> planRoom(const Project& p, const LightPlanInputs& inputs)
{
    LightPlanScope scope;
    scope.room = "r1";
    const LightPlanResult result = planLighting(p.plan, scope, inputs);
    requireOk(result.status);
    REQUIRE(result.rooms.size() == 1);
    return result.rooms[0].lights;
}

// A planned downlight marker in room r1.
LightMarker downlightAt(double x, double y)
{
    LightMarker l;
    l.id = "l9fix0001";
    l.kind = LightKind::Ceiling;
    l.room = "r1";
    l.x = x;
    l.y = y;
    l.z = 3.0;
    l.fixture = "downlight";
    l.role = LightRole::Main;
    l.lumens = 800.0;
    l.kelvin = 3000.0;
    l.ies = "downlight_wide";
    l.scenes = {{"day", 0.0}, {"evening", 1.0}, {"night", 0.0}};
    l.planned = true;
    return l;
}

// The light_fixtures part maker.
const PartMaker& fixtureMaker()
{
    for (const PartMaker* maker : allPartMakers()) {
        if (maker->id() == "light_fixtures") return *maker;
    }
    FAIL("the light_fixtures part maker is not registered");
    throw;
}

// Runs the maker on the first floor of a project.
PartOutput makeFixtures(const Project& p)
{
    static const std::vector<double> levels{0.0};
    static const std::vector<FloorBuild> floors;
    PartInput input;
    input.project = &p;
    input.floor = &p.plan.floors[0];
    input.floorIndex = 0;
    input.levels = &levels;
    input.floors = &floors;
    return fixtureMaker().floorParts(input);
}

}

TEST_CASE("the light fixture types and room lighting rules are registered", "[core][lightplan]")
{
    std::vector<std::string> fixtures;
    for (const LightFixtureType* t : allLightFixtures()) fixtures.emplace_back(t->id());
    for (const char* id : {"downlight", "accent_spot", "wall_washer", "ceiling_light", "pendant", "wall_sconce", "bedside_light",
                           "mirror_light", "cabinet_strip", "floor_lamp", "step_light", "entrance_light", "bollard", "facade_uplight"}) {
        INFO(id);
        CHECK(std::find(fixtures.begin(), fixtures.end(), id) != fixtures.end());
    }
    for (const LightFixtureType* t : allLightFixtures()) {
        INFO(t->id());
        CHECK_FALSE(t->pieces().empty());
        CHECK(t->lumens() > 0.0);
        const std::string_view light = t->lightType();
        CHECK((light == "point" || light == "spot" || light == "rect"));
        if (!t->iesProfile().empty()) CHECK(builtInIesText(t->iesProfile()).has_value());
    }
    for (const char* id : {"living", "kitchen", "dining", "bedroom", "bathroom", "hall", "office", "storage", "utility", "other"}) {
        INFO(id);
        CHECK(findLightPlanRule(id) != nullptr);
    }
    CHECK(lightPlanRuleFor(std::string("kitchen"))->id() == "kitchen");
    CHECK(lightPlanRuleFor(std::string("garage"))->id() == "utility");
    CHECK(lightPlanRuleFor(std::string("conservatory"))->id() == "other");
    CHECK(lightPlanRuleFor(std::nullopt)->id() == "other");
    CHECK(lightRoleFromName("task") == std::optional<LightRole>(LightRole::Task));
    CHECK_FALSE(lightRoleFromName("ambient").has_value());
    CHECK(lightRoleName(LightRole::Accent) == "accent");
}

TEST_CASE("a bedroom gets one ceiling light and a reading light each side of the bed head", "[core][lightplan]")
{
    Project p = typedRoom("bedroom");
    p.plan.floors[0].items.push_back(itemAt("i1", "bed1", 2.5, 1.1, 1.6, 2.0, 0.5));
    const std::vector<LightMarker> lights = planRoom(p, inputsFor({{"bed1", {"bed"}}}));
    const std::vector<LightMarker> main = ofFixture(lights, "ceiling_light");
    REQUIRE(main.size() == 1);
    CHECK(main[0].role == std::optional<LightRole>(LightRole::Main));
    CHECK_THAT(main[0].z, WithinAbs(3.0, 1e-9));
    CHECK_THAT(*main[0].lumens, WithinAbs(2.0 * kMaxMainLumens, 1e-6));
    CHECK(main[0].kelvin == std::optional<double>(2700.0));
    CHECK_FALSE(main[0].ies.has_value());
    // No window: the main light stays on by day.
    CHECK(levelIn(main[0], "day") == 1.0);
    CHECK(levelIn(main[0], "night") == 0.0);

    std::vector<LightMarker> bedside = ofFixture(lights, "bedside_light");
    REQUIRE(bedside.size() == 2);
    std::sort(bedside.begin(), bedside.end(), [](const LightMarker& a, const LightMarker& b) { return a.x < b.x; });
    CHECK_THAT(bedside[0].x, WithinAbs(1.45, 1e-6));
    CHECK_THAT(bedside[1].x, WithinAbs(3.55, 1e-6));
    for (const LightMarker& l : bedside) {
        CHECK_THAT(l.y, WithinAbs(0.1, 1e-6));
        CHECK_THAT(l.z, WithinAbs(kBedsideLightHeight, 1e-9));
        CHECK_THAT(l.rotation, WithinAbs(0.0, 1e-9));
        CHECK(l.kind == LightKind::Wall);
        CHECK(l.role == std::optional<LightRole>(LightRole::Task));
        CHECK(l.ies == std::optional<std::string>("downlight_wide"));
        CHECK(levelIn(l, "evening") == 1.0);
    }
    for (const LightMarker& l : lights) {
        CHECK(l.planned);
        CHECK(l.room == std::optional<Id>("r1"));
        CHECK(l.scenes.size() == 3);
        CHECK_FALSE(l.asset.has_value());
        requireOk(checkLightPlanFields(l, "/x"));
    }
}

TEST_CASE("a window turns a room's main light off by day", "[core][lightplan]")
{
    Project p = typedRoom("bedroom");
    addOpeningTo(p.plan.floors[0], "o1", "w11", 2.5, OpeningType::Window, 1.2, 1.2, 0.9);
    const std::vector<LightMarker> lights = planRoom(p, inputsFor({}));
    const std::vector<LightMarker> main = ofFixture(lights, "ceiling_light");
    REQUIRE(main.size() == 1);
    CHECK(levelIn(main[0], "day") == 0.0);
    CHECK(levelIn(main[0], "evening") == 0.6);
}

TEST_CASE("a kitchen gets a grid of downlights spaced by its ceiling height and sharing its light level", "[core][lightplan]")
{
    const Project p = typedRoom("kitchen");
    const std::vector<LightMarker> lights = planRoom(p, inputsFor({}));
    const std::vector<LightMarker> downlights = ofFixture(lights, "downlight");
    REQUIRE(downlights.size() == 9);
    const double area = roomShape(p.plan.floors[0], p.plan.floors[0].rooms[0]).area;
    for (const LightMarker& l : downlights) {
        CHECK_THAT(*l.lumens, WithinAbs(300.0 * area / kLightUtilisation / 9.0, 1e-6));
        CHECK(l.kelvin == std::optional<double>(3000.0));
        CHECK(l.ies == std::optional<std::string>("downlight_wide"));
        CHECK(l.x > 0.1 + kMinDownlightWallOffset - 1e-6);
        CHECK(l.x < 4.9 - kMinDownlightWallOffset + 1e-6);
    }
    // Spaced 1.5 m apart (half the 3 m ceiling), the outer ones 0.75 m from the walls across the 4.8 m.
    std::vector<double> xs;
    for (const LightMarker& l : downlights) xs.push_back(l.x);
    std::sort(xs.begin(), xs.end());
    CHECK_THAT(xs.front(), WithinAbs(0.85, 1e-6));
    CHECK_THAT(xs.back(), WithinAbs(4.15, 1e-6));
}

TEST_CASE("pendants hang over a dining table, more of them over a longer one", "[core][lightplan]")
{
    Project p = typedRoom("dining");
    p.plan.floors[0].items.push_back(itemAt("i1", "table1", 2.5, 2.0, 1.8, 0.9, 0.75));
    const std::vector<LightMarker> lights = planRoom(p, inputsFor({{"table1", {"table"}}}));
    std::vector<LightMarker> pendants = ofFixture(lights, "pendant");
    REQUIRE(pendants.size() == 2);
    std::sort(pendants.begin(), pendants.end(), [](const LightMarker& a, const LightMarker& b) { return a.x < b.x; });
    CHECK_THAT(pendants[0].x, WithinAbs(2.5 - kPendantSpacing / 2.0, 1e-6));
    CHECK_THAT(pendants[1].x, WithinAbs(2.5 + kPendantSpacing / 2.0, 1e-6));
    const double raise = kPendantRaise * (3.0 - kPendantBaseCeiling) / 0.3;
    for (const LightMarker& l : pendants) {
        CHECK_THAT(l.y, WithinAbs(2.0, 1e-6));
        CHECK_THAT(l.z, WithinAbs(0.75 + kPendantAboveTable + raise, 1e-6));
        CHECK(l.role == std::optional<LightRole>(LightRole::Task));
        CHECK(l.ies == std::optional<std::string>("pendant"));
    }
}

TEST_CASE("a library lamp tagged with the fixture stands in, preferring the room's style", "[core][lightplan]")
{
    AssetChoice plain = choice("lamp_a", "lamp", 0.3, 0.3, 0.4);
    plain.tags = {"pendant"};
    AssetChoice styled = choice("lamp_b", "lamp", 0.3, 0.3, 0.4);
    styled.tags = {"pendant", "cottage"};
    AssetChoice other = choice("lamp_c", "lamp", 0.3, 0.3, 0.4);
    other.tags = {"floor_lamp"};
    const std::vector<AssetChoice> lamps{plain, styled, other};
    CHECK(chooseLamp(lamps, "pendant", std::nullopt) == std::optional<std::string>("lamp_a"));
    CHECK(chooseLamp(lamps, "pendant", std::string("cottage")) == std::optional<std::string>("lamp_b"));
    CHECK(chooseLamp(lamps, "pendant", std::string("modern")) == std::optional<std::string>("lamp_a"));
    CHECK_FALSE(chooseLamp(lamps, "downlight", std::nullopt).has_value());

    Project p = typedRoom("dining");
    p.plan.floors[0].rooms[0].interiorStyle = "cottage";
    p.plan.floors[0].items.push_back(itemAt("i1", "table1", 2.5, 2.0, 1.0, 0.9, 0.75));
    LightPlanInputs inputs = inputsFor({{"table1", {"table"}}});
    inputs.lamps = lamps;
    const std::vector<LightMarker> pendants = ofFixture(planRoom(p, inputs), "pendant");
    REQUIRE(pendants.size() == 1);
    CHECK(pendants[0].asset == std::optional<std::string>("lamp_b"));
}

TEST_CASE("planning a building plans every room and the outside of the ground floor", "[core][lightplan]")
{
    const Project p = typedRoom("living");
    const LightPlanResult result = planLighting(p.plan, LightPlanScope{}, inputsFor({}, true));
    requireOk(result.status);
    REQUIRE(result.rooms.size() == 2);
    CHECK(result.rooms[0].room == std::optional<Id>("r1"));
    CHECK(result.rooms[0].rule == "living");
    CHECK_FALSE(result.rooms[1].room.has_value());
    CHECK(result.rooms[1].rule == "outside");
    const std::vector<LightMarker> uplights = ofFixture(result.rooms[1].lights, "facade_uplight");
    CHECK_FALSE(uplights.empty());
    for (const LightMarker& l : uplights) {
        CHECK(roomAt(p.plan.floors[0], {l.x, l.y}).empty());
        CHECK(l.kelvin == std::optional<double>(kOutsideKelvin));
        CHECK(levelIn(l, "day") == 0.0);
        CHECK(levelIn(l, "evening") == 1.0);
    }

    LightPlanScope missing;
    missing.room = "r404";
    CHECK(planLighting(p.plan, missing, inputsFor({})).status.code == ErrorCode::NotFound);
    LightPlanScope noFloor;
    noFloor.floor = "f404";
    CHECK(planLighting(p.plan, noFloor, inputsFor({})).status.code == ErrorCode::NotFound);
}

TEST_CASE("outer doors get an entrance light each side, outside the wall", "[core][lightplan]")
{
    Project p = typedRoom("hall");
    addOpeningTo(p.plan.floors[0], "o1", "w13", 2.5, OpeningType::Door, 0.9, 2.1, 0.0);
    const LightPlanResult result = planLighting(p.plan, LightPlanScope{}, inputsFor({}, true));
    requireOk(result.status);
    REQUIRE(result.rooms.size() == 2);
    const std::vector<LightMarker> entrance = ofFixture(result.rooms[1].lights, "entrance_light");
    REQUIRE(entrance.size() == 2);
    for (const LightMarker& l : entrance) {
        CHECK_THAT(l.y, WithinAbs(4.1, 1e-6));
        CHECK_THAT(l.z, WithinAbs(kEntranceLightHeight, 1e-9));
        CHECK(l.role == std::optional<LightRole>(LightRole::Main));
        CHECK(levelIn(l, "night") == 0.3);
    }
    // The hall's step lights stay clear of the door.
    for (const LightMarker& l : ofFixture(result.rooms[0].lights, "step_light")) {
        const bool besideDoor = l.y > 3.8 && l.x > 2.5 - 0.45 - kOpeningClearance && l.x < 2.5 + 0.45 + kOpeningClearance;
        CHECK_FALSE(besideDoor);
    }
}

TEST_CASE("plan lighting puts the lights in as one step, replaces its own and keeps lights placed by hand", "[core][lightplan][commands]")
{
    Project p = typedRoom("kitchen");
    LightMarker hand;
    hand.id = "l1hand001";
    hand.room = "r1";
    hand.x = 1.0;
    hand.y = 1.0;
    hand.z = 2.9;
    p.plan.floors[0].lights.push_back(hand);
    const Plan before = p.plan;

    LightPlanScope scope;
    scope.room = "r1";
    const LightPlanResult planned = planLighting(p.plan, scope, inputsFor({}));
    requireOk(planned.status);
    PlanLightingCommand first(planned.rooms);
    requireOk(first.apply(p));
    CHECK(first.changes() == Change::Lights);
    CHECK(first.floorId() == "f1");
    CHECK(first.replaced() == 0);
    const std::vector<Id> ids = first.lightIds();
    REQUIRE(ids.size() == 9);
    CHECK(p.plan.floors[0].lights.size() == 10);
    requireOk(checkPlan(p.plan));
    for (const Id& id : ids) {
        const LightMarker* l = findLight(p.plan.floors[0], id);
        REQUIRE(l != nullptr);
        CHECK(l->planned);
    }

    first.undo(p);
    CHECK(p.plan == before);
    requireOk(first.apply(p));
    CHECK(first.lightIds() == ids);

    PlanLightingCommand again(planned.rooms);
    requireOk(again.apply(p));
    CHECK(again.replaced() == 9);
    CHECK(p.plan.floors[0].lights.size() == 10);
    CHECK(findLight(p.plan.floors[0], "l1hand001") != nullptr);

    ClearPlannedLightsCommand clear(scope);
    requireOk(clear.apply(p));
    CHECK(clear.removed() == 9);
    REQUIRE(p.plan.floors[0].lights.size() == 1);
    CHECK(p.plan.floors[0].lights[0].id == "l1hand001");
    ClearPlannedLightsCommand nothing(scope);
    CHECK(nothing.apply(p).code == ErrorCode::NotFound);
    clear.undo(p);
    CHECK(p.plan.floors[0].lights.size() == 10);

    PlannedRoomLights wrong = planned.rooms[0];
    wrong.room = "r404";
    PlanLightingCommand refused({wrong});
    CHECK(refused.apply(p).code == ErrorCode::NotFound);
    PlannedRoomLights tooHigh = planned.rooms[0];
    tooHigh.lights[0].z = 9.0;
    PlanLightingCommand high({tooHigh});
    CHECK(high.apply(p).code == ErrorCode::InvalidValue);
}

TEST_CASE("the light scene and a light's look are undoable commands", "[core][lightplan][commands]")
{
    Project p = typedRoom("kitchen");
    p.plan.floors[0].lights.push_back(downlightAt(2.5, 2.0));
    SetLightSceneCommand night(std::string("night"));
    requireOk(night.apply(p));
    CHECK(p.plan.lightScene == std::optional<std::string>("night"));
    requireOk(checkPlan(p.plan));
    night.undo(p);
    CHECK_FALSE(p.plan.lightScene.has_value());
    SetLightSceneCommand bad(std::string("dusk"));
    CHECK(bad.apply(p).code == ErrorCode::InvalidValue);

    LightLook look = lightLookOf(p.plan.floors[0].lights[0]);
    look.fixture = "wall_sconce";
    look.kelvin = 2200.0;
    look.scenes = {{"night", 0.5}, {"day", 0.0}};
    SetLightLookCommand change("l9fix0001", look);
    requireOk(change.apply(p));
    const LightMarker& changed = p.plan.floors[0].lights[0];
    CHECK(changed.fixture == std::optional<std::string>("wall_sconce"));
    CHECK(changed.kind == LightKind::Wall);
    REQUIRE(changed.scenes.size() == 2);
    CHECK(changed.scenes[0].scene == "day");
    change.undo(p);
    CHECK(p.plan.floors[0].lights[0] == downlightAt(2.5, 2.0));

    look.fixture = "chandelier_9000";
    SetLightLookCommand unknown("l9fix0001", look);
    CHECK(unknown.apply(p).code == ErrorCode::InvalidValue);
    look.fixture.reset();
    look.kelvin = 500.0;
    SetLightLookCommand cold("l9fix0001", look);
    CHECK(cold.apply(p).code == ErrorCode::InvalidValue);
    SetLightLookCommand nobody("l404", lightLookOf(p.plan.floors[0].lights[0]));
    CHECK(nobody.apply(p).code == ErrorCode::NotFound);
}

TEST_CASE("the plan format 18 light fields are checked", "[core][lightplan]")
{
    LightMarker l = downlightAt(1.0, 1.0);
    requireOk(checkLightPlanFields(l, "/l"));
    LightMarker bad = l;
    bad.rotation = 360.0;
    CHECK(checkLightPlanFields(bad, "/l").where == "/l/rotation");
    bad = l;
    bad.lumens = -1.0;
    CHECK(checkLightPlanFields(bad, "/l").where == "/l/lumens");
    bad = l;
    bad.kelvin = 20000.0;
    CHECK(checkLightPlanFields(bad, "/l").where == "/l/kelvin");
    bad = l;
    bad.ies = "Bad Name";
    CHECK(checkLightPlanFields(bad, "/l").where == "/l/ies");
    bad = l;
    bad.scenes = {{"night", 0.0}, {"day", 1.0}};
    CHECK(checkLightPlanFields(bad, "/l").where == "/l/scenes");
    bad = l;
    bad.scenes = {{"dusk", 0.5}};
    CHECK(checkLightPlanFields(bad, "/l").where == "/l/scenes");
    bad = l;
    bad.scenes = {{"day", 1.5}};
    CHECK(checkLightPlanFields(bad, "/l").where == "/l/scenes");

    Project p = typedRoom("kitchen");
    p.plan.lightScene = "dusk";
    CHECK(checkPlan(p.plan).where == "/light_scene");
}

TEST_CASE("scenes set each light's level and colour temperature", "[core][lightplan]")
{
    CHECK(defaultSceneLevel(LightRole::Main, "day", false, false) == 1.0);
    CHECK(defaultSceneLevel(LightRole::Main, "day", true, false) == 0.0);
    CHECK(defaultSceneLevel(LightRole::Main, "evening", true, false) == 0.6);
    CHECK(defaultSceneLevel(LightRole::Task, "evening", true, false) == 1.0);
    CHECK(defaultSceneLevel(LightRole::Accent, "night", true, false) == 0.2);
    CHECK(defaultSceneLevel(LightRole::Task, "night", true, false) == 0.0);
    CHECK(defaultSceneLevel(LightRole::Accent, "night", true, true) == 0.15);
    CHECK(sceneKelvin("day", 4000.0) == 4000.0);
    CHECK(sceneKelvin("evening", 4000.0) == kEveningKelvin);
    CHECK(sceneKelvin("night", 2700.0) == kNightKelvin);
    CHECK(sceneKelvin("night", 1800.0) == 1800.0);

    const std::array<double, 3> warm = kelvinColour(2700.0);
    CHECK(warm[0] == 1.0);
    CHECK(warm[1] < 1.0);
    CHECK(warm[2] < warm[1]);
    const std::array<double, 3> white = kelvinColour(6600.0);
    CHECK(white[2] > 0.9);
    const std::array<double, 3> cool = kelvinColour(9000.0);
    CHECK(cool[2] == 1.0);
    CHECK(cool[0] < 1.0);

    Plan plan;
    LightMarker l = downlightAt(1.0, 1.0);
    l.lumens = 1000.0;
    l.scenes = {{"evening", 0.6}};
    CHECK(markerShine(plan, l, 10.0).lumens == 1000.0);
    plan.lightScene = "evening";
    const MarkerShine evening = markerShine(plan, l, 10.0);
    CHECK_THAT(evening.lumens, WithinAbs(600.0, 1e-9));
    REQUIRE(evening.colour);
    CHECK(*evening.colour == kelvinColour(2700.0));
    plan.lightScene = "night";
    CHECK(markerShine(plan, l, 10.0).level == 1.0);
}

TEST_CASE("the build leaves fixture lights to their fixture and dims plain lights by the scene", "[core][lightplan][build]")
{
    Project p = typedRoom("kitchen");
    Floor& floor = p.plan.floors[0];
    floor.lights.push_back(downlightAt(2.5, 2.0));
    LightMarker plain;
    plain.id = "l9plain01";
    plain.room = "r1";
    plain.x = 1.0;
    plain.y = 1.0;
    plain.z = 2.9;
    plain.scenes = {{"evening", 0.5}};
    floor.lights.push_back(plain);
    const double area = roomShape(floor, floor.rooms[0]).area;

    std::vector<LightBuild> lights = floorLights(floor, 0.0);
    REQUIRE(lights.size() == 1);
    CHECK(lights[0].id == "l9plain01");
    CHECK(lights[0].power == lightPower(LightKind::Ceiling, area));
    CHECK(lights[0].colour == kLightColour);

    lights = floorLights(floor, 0.0, std::string("evening"));
    REQUIRE(lights.size() == 1);
    CHECK_THAT(lights[0].power, WithinAbs(blenderWatts(markerLumens(LightKind::Ceiling, area) * 0.5), 1e-9));
    floor.lights[1].scenes = {{"night", 0.0}};
    CHECK(floorLights(floor, 0.0, std::string("night")).empty());
    floor.lights[1].kelvin = 4000.0;
    lights = floorLights(floor, 0.0, std::string("day"));
    REQUIRE(lights.size() == 1);
    const std::array<double, 3> c = kelvinColour(4000.0);
    CHECK(lights[0].colour == Vec3{c[0], c[1], c[2]});
}

TEST_CASE("the light_fixtures maker builds Plynth's body and gives the fixture's shaped light", "[core][lightplan][build]")
{
    Project p = typedRoom("kitchen");
    p.plan.floors[0].lights.push_back(downlightAt(2.5, 2.0));
    PartOutput out = makeFixtures(p);
    REQUIRE(out.parts.size() == 1);
    const BuildPart& part = out.parts[0];
    CHECK(part.kind == "light_fixture");
    CHECK(part.id == "l9fix0001");
    REQUIRE(part.prisms.size() == 2);
    CHECK_THAT(part.prisms[0].top, WithinAbs(3.0, 1e-9));
    CHECK_THAT(part.prisms[0].bottom, WithinAbs(2.98, 1e-9));
    REQUIRE(out.spots.size() == 1);
    const SpotLight& spot = out.spots[0];
    CHECK(spot.id == "l9fix0001");
    CHECK(spot.type == "spot");
    CHECK(spot.facing == Vec3{0.0, 0.0, -1.0});
    CHECK_THAT(spot.position.x, WithinAbs(2.5, 1e-9));
    CHECK_THAT(spot.position.y, WithinAbs(-2.0, 1e-9));
    CHECK_THAT(spot.position.z, WithinAbs(2.97, 1e-9));
    CHECK_THAT(spot.power, WithinAbs(blenderWatts(800.0), 1e-9));
    CHECK(spot.angle == 60.0);
    CHECK(spot.ies == "downlight_wide");
    const std::array<double, 3> c = kelvinColour(3000.0);
    CHECK(spot.colour == Vec3{c[0], c[1], c[2]});
    CHECK(fixtureMaker().listedFor(p));

    p.plan.lightScene = "night";
    out = makeFixtures(p);
    CHECK(out.parts.size() == 1);
    CHECK(out.spots.empty());

    p.plan.floors[0].lights[0].fixture = "chandelier_9000";
    out = makeFixtures(p);
    CHECK(out.parts.empty());
    REQUIRE(out.problems.size() == 1);
    CHECK(out.problems[0].code == "light_fixture_unknown");

    Project bare = typedRoom("kitchen");
    CHECK_FALSE(fixtureMaker().listedFor(bare));
}

TEST_CASE("a pendant hangs on a cable from the ceiling", "[core][lightplan][build]")
{
    Project p = typedRoom("dining");
    LightMarker l = downlightAt(2.5, 2.0);
    l.fixture = "pendant";
    l.z = 1.7;
    p.plan.floors[0].lights.push_back(l);
    const PartOutput out = makeFixtures(p);
    REQUIRE(out.parts.size() == 1);
    const std::vector<PartPrism>& prisms = out.parts[0].prisms;
    REQUIRE(prisms.size() == 3);
    CHECK_THAT(prisms[1].bottom, WithinAbs(1.7, 1e-9));
    CHECK_THAT(prisms[2].bottom, WithinAbs(1.94, 1e-9));
    CHECK_THAT(prisms[2].top, WithinAbs(3.0, 1e-9));
}

TEST_CASE("an export lists a fixture's IES profile on its light", "[core][lightplan][assembly]")
{
    Project p = typedRoom("kitchen");
    p.plan.floors[0].lights.push_back(downlightAt(2.5, 2.0));
    p.plan.floors[0].lights[0].iesBrightness = true;
    const ExportAssembly made = makeExportAssembly(ExportReport{}, nullptr, p);
    const auto found = std::find_if(made.components.begin(), made.components.end(),
                                    [](const AssemblyComponent& c) { return c.kind == AssemblyComponentKind::Light && c.fixture == "l9fix0001"; });
    REQUIRE(found != made.components.end());
    CHECK(found->light == AssemblyLightKind::Spot);
    CHECK(found->ies == "downlight_wide");
    CHECK(found->iesBrightness);
    const Json json = exportAssemblyToJson(made);
    const ExportAssemblyRead read = exportAssemblyFromJson(json);
    requireOk(read.status);
    CHECK(read.assembly == made);
}

TEST_CASE("Plynth's own IES profiles read back and differ in beam", "[core][ies]")
{
    const std::vector<std::string> names = builtInIesNames();
    CHECK(names == std::vector<std::string>{"downlight_narrow", "downlight_wide", "wall_washer", "sconce_up_down", "pendant"});
    for (const std::string& name : names) {
        INFO(name);
        const std::optional<std::string> text = builtInIesText(name);
        REQUIRE(text);
        CHECK(text->rfind("IESNA:LM-63-2002\n", 0) == 0);
        CHECK(text->find("TILT=NONE") != std::string::npos);
        IesData data;
        requireOk(parseIes(*text, data));
        CHECK(data.lumens == kBuiltInIesLumens);
        CHECK(data.vertical.size() == 37);
        CHECK(data.candela.size() == data.vertical.size() * data.horizontal.size());
    }
    IesData washer;
    requireOk(parseIes(*builtInIesText("wall_washer"), washer));
    CHECK(washer.horizontal.size() == 13);
    CHECK_FALSE(builtInIesText("spotlight_x").has_value());

    const std::vector<IesProfileInfo> listed = listIesProfiles({});
    REQUIRE(listed.size() == 5);
    const auto info = [&](const std::string& name) {
        return *std::find_if(listed.begin(), listed.end(), [&](const IesProfileInfo& i) { return i.name == name; });
    };
    CHECK(info("downlight_narrow").builtIn);
    CHECK(info("downlight_narrow").beamAngle < info("downlight_wide").beamAngle);
    CHECK(info("downlight_narrow").peakCandela > info("downlight_wide").peakCandela);
    CHECK_THAT(info("downlight_wide").beamAngle, WithinAbs(60.0, 10.0));
}

TEST_CASE("an IES file with a missing tilt line, another photometry type or too few values is refused", "[core][ies]")
{
    IesData data;
    CHECK(parseIes("IESNA:LM-63-2002\n1 1000 1 2 1 1 2 0 0 0\n", data).code == ErrorCode::InvalidValue);
    CHECK(parseIes("TILT=lamp.tlt\n", data).code == ErrorCode::InvalidValue);
    CHECK(parseIes("TILT=NONE\n1 1000 1 2 1 2 2 0 0 0\n1 1 10\n0 90\n0\n10 5\n", data).code == ErrorCode::InvalidValue);
    CHECK(parseIes("TILT=NONE\n1 1000 1 2 1 1 2 0 0 0\n1 1 10\n0 90\n0\n10\n", data).code == ErrorCode::InvalidValue);
    CHECK(parseIes("TILT=NONE\n1 1000 1 2 1 1 2 0 0 0\n1 1 10\n90 0\n0\n10 5\n", data).code == ErrorCode::InvalidValue);
    requireOk(parseIes("IESNA91\nTILT=INCLUDE\n1\n2\n0 90\n1 1\n1 -1 2 2 1 1 2 0 0 0\n1 1 10\n0 90\n0\n10 5\n", data));
    CHECK(data.lumens == -1.0);
    CHECK(data.candela == std::vector<double>{20.0, 10.0});
}

TEST_CASE("a user's IES file goes into the library and out again", "[core][ies]")
{
    TempDir tmp("ies-library");
    const std::filesystem::path library = tmp.path() / "Library";
    const std::filesystem::path file = tmp.path() / "My Cove Light.IES";
    {
        std::ofstream out(file, std::ios::binary);
        out << *builtInIesText("downlight_wide");
    }
    CHECK(iesNameFromFile(file) == "my_cove_light");
    IesProfileInfo imported;
    requireOk(importIesFile(library, file, "", false, imported));
    CHECK(imported.name == "my_cove_light");
    CHECK_FALSE(imported.builtIn);
    CHECK(std::filesystem::exists(iesFolder(library) / "my_cove_light.ies"));
    CHECK(importIesFile(library, file, "", false, imported).code == ErrorCode::AlreadyExists);
    requireOk(importIesFile(library, file, "", true, imported));
    CHECK(importIesFile(library, file, "pendant", false, imported).code == ErrorCode::InvalidValue);
    CHECK(importIesFile(library, file, "Bad Name", false, imported).code == ErrorCode::InvalidValue);
    CHECK(importIesFile(library, tmp.path() / "none.ies", "x", false, imported).code == ErrorCode::NotFound);

    REQUIRE(listIesProfiles(library).size() == 6);
    CHECK(findIesProfile(library, "my_cove_light").has_value());
    CHECK(iesProfileText(library, "my_cove_light").has_value());

    const std::filesystem::path exportIes = tmp.path() / "export" / std::string(kExportIesFolder);
    std::vector<std::string> missing;
    requireOk(writeIesFiles(library, {"my_cove_light", "pendant", "pendant", "gone"}, exportIes, missing));
    CHECK(missing == std::vector<std::string>{"gone"});
    CHECK(std::filesystem::exists(exportIes / "my_cove_light.ies"));
    CHECK(std::filesystem::exists(exportIes / "pendant.ies"));
    missing.clear();
    requireOk(writeIesFiles(library, {"pendant"}, exportIes, missing));
    CHECK_FALSE(std::filesystem::exists(exportIes / "my_cove_light.ies"));

    CHECK(removeIesProfile(library, "pendant").code == ErrorCode::InvalidValue);
    requireOk(removeIesProfile(library, "my_cove_light"));
    CHECK(removeIesProfile(library, "my_cove_light").code == ErrorCode::NotFound);
    CHECK(listIesProfiles(library).size() == 5);
}

TEST_CASE("a lamp asset's light may name an IES profile", "[core][ies][assets]")
{
    AssetLight light;
    light.ies = "downlight_wide";
    light.iesBrightness = true;
    requireOk(checkAssetLight(light));
    light.ies = "Bad Name";
    CHECK(checkAssetLight(light).code == ErrorCode::InvalidValue);
}

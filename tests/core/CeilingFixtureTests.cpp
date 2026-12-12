#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/CeilingFixtures.h>
#include <plynth/core/FalseCeilings.h>
#include <plynth/core/GameplayData.h>
#include <plynth/core/LightOutput.h>
#include <plynth/core/PartAssets.h>
#include <plynth/core/Rooms.h>
#include <plynth/core/commands/CeilingFixtureCommands.h>
#include <plynth/core/commands/PartAssetCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// The square project with its inside as room r1 (floor 0.1 to 3.9 each way, ceiling 3 metres).
Project office()
{
    Project p = test::squareProjectWithWalls();
    Room room;
    room.id = "r1";
    room.walls = {"w1", "w2", "w3", "w4"};
    p.plan.floors[0].rooms.push_back(room);
    return p;
}

// The floor area of room r1 of a project.
double roomArea(const Project& p)
{
    return roomShape(p.plan.floors[0], p.plan.floors[0].rooms[0]).area;
}

// A fixture set in room r1.
FixtureSet setOf(const std::string& id, const std::string& kind, const std::string& layout)
{
    FixtureSet set;
    set.id = id;
    set.room = "r1";
    set.kind = kind;
    set.layout = layout;
    return set;
}

// A library with a downlight, a vent and one far too big for anything.
BuildAssetSource fixtureLibrary()
{
    return [](std::string_view id) -> std::optional<BuildAssetState> {
        const std::filesystem::path path = "C:/library/items/kit/asset.blend";
        const auto sized = [&](double w, double d, double h) { return BuildAssetState{path, false, "", {}, ItemSize{w, d, h}}; };
        if (id == "downlight_kit") return sized(0.1, 0.1, 0.02);
        if (id == "vent_kit") return sized(0.6, 0.6, 0.03);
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

// The part of a fixture set on the first floor. Null when there is none.
const BuildPart* partOf(const BuildPlan& plan, const Id& id)
{
    for (const BuildPart& part : plan.floorParts.at(0)) {
        if (part.id == id && part.kind == "ceiling_fixture") return &part;
    }
    return nullptr;
}

// Whether the build plan lists a problem with this code about an object.
bool planHas(const BuildPlan& plan, const std::string& code, const Id& object)
{
    return std::any_of(plan.problems.begin(), plan.problems.end(),
                       [&](const BuildProblem& p) { return p.code == code && p.object == object; });
}

// The gameplay file's JSON of a project the way the export puts its lights together.
Json gameplayJsonOf(const Project& p, const BuildPlan& plan, bool withSpots)
{
    std::vector<GameplayLight> lights = planLights(p.plan);
    for (GameplayLight& strip : planStripLights(p.plan, plan.stripLights)) lights.push_back(std::move(strip));
    if (withSpots) {
        for (GameplayLight& spot : planSpotLights(p.plan, plan.spotLights)) lights.push_back(std::move(spot));
    }
    return gameplayToJson(gameplayData("Office", p.plan, plan.floors, lights));
}

// The placements of one fixture set on the first floor.
std::vector<PartAssetPlacement> placementsOf(const BuildPlan& plan, const Id& id)
{
    std::vector<PartAssetPlacement> out;
    for (const PartAssetPlacement& p : plan.partAssets.at(0)) {
        if (p.part == id) out.push_back(p);
    }
    return out;
}

}

TEST_CASE("the fixture set defaults are valid", "[core][fixtures][contract433]")
{
    CHECK(checkFixtureSetValues(FixtureSet{}, "").ok());
    CHECK(FixtureSet{}.kind == "downlight");
    CHECK(findFixtureKind("No Such") == nullptr);
}

TEST_CASE("the built in fixture kinds are registered with their size, power and cut", "[core][fixtures]")
{
    std::vector<std::string> ids;
    for (const FixtureKind* kind : allFixtureKinds()) ids.emplace_back(kind->id());
    CHECK(ids == std::vector<std::string>{"downlight", "bare_bulb", "supply_vent", "return_vent", "linear_diffuser", "sprinkler",
                                          "smoke_detector", "access_panel"});
    const FixtureKind* downlight = findFixtureKind("downlight");
    REQUIRE(downlight);
    CHECK(downlight->lights());
    CHECK(downlight->defaultPower() > 0.0);
    CHECK(downlight->cutsFalseCeiling());
    CHECK(downlight->lightAngle() == 60.0);
    const FixtureKind* bulb = findFixtureKind("bare_bulb");
    REQUIRE(bulb);
    CHECK(bulb->lights());
    CHECK(bulb->defaultPower() > 0.0);
    CHECK_FALSE(bulb->cutsFalseCeiling());
    CHECK(bulb->lightAngle() > 150.0);
    CHECK(bulb->lightAngle() <= 180.0);
    const FixtureKind* sprinkler = findFixtureKind("sprinkler");
    REQUIRE(sprinkler);
    CHECK_FALSE(sprinkler->lights());
    CHECK_FALSE(sprinkler->cutsFalseCeiling());
    for (const FixtureKind* kind : allFixtureKinds()) {
        CHECK(kind->size().width > 0.0);
        CHECK(kind->size().depth > 0.0);
        CHECK(kind->size().height > 0.0);
    }
}

TEST_CASE("fixture set values are checked by the plan rules", "[core][fixtures]")
{
    FixtureSet set = setOf("cf1", "downlight", "grid");
    CHECK(checkFixtureSetValues(set, "").ok());
    set.layout = "ring";
    CHECK(checkFixtureSetValues(set, "/s").where == "/s/layout");
    set = setOf("cf1", "Down Light", "grid");
    CHECK_FALSE(checkFixtureSetValues(set, "").ok());
    set = setOf("cf1", "downlight", "grid");
    set.spacing = 0.0;
    CHECK_FALSE(checkFixtureSetValues(set, "").ok());
    set.spacing = 1.0;
    set.count = -1;
    CHECK_FALSE(checkFixtureSetValues(set, "").ok());
    set.count = 4;
    set.power = 900.0;
    CHECK_FALSE(checkFixtureSetValues(set, "").ok());
    set.power = 6.0;
    set.material = "no good";
    CHECK_FALSE(checkFixtureSetValues(set, "").ok());
    CHECK(checkFixtureSetValues(setOf("cf1", "chandelier", "grid"), "").ok());
}

TEST_CASE("fixture positions follow the grid, edge, count and point layouts", "[core][fixtures]")
{
    const Project p = office();
    const Floor& f = p.plan.floors[0];

    FixtureSet grid = setOf("cf1", "downlight", "grid");
    std::vector<PlanXY> at = fixturePositions(f, grid);
    REQUIRE(at.size() == 9);
    CHECK(at[0].x == Approx(0.8));
    CHECK(at[0].y == Approx(0.8));
    CHECK(at[1].x == Approx(2.0));
    CHECK(at[8].x == Approx(3.2));
    CHECK(at[8].y == Approx(3.2));

    FixtureSet edge = setOf("cf2", "downlight", "edge");
    edge.spacing = 1.3;
    at = fixturePositions(f, edge);
    REQUIRE(at.size() == 8);
    for (const PlanXY& q : at) {
        const bool nearWall = std::fabs(q.x - 0.7) < 1e-6 || std::fabs(q.x - 3.3) < 1e-6 || std::fabs(q.y - 0.7) < 1e-6 ||
                              std::fabs(q.y - 3.3) < 1e-6;
        CHECK(nearWall);
    }

    FixtureSet count = setOf("cf3", "smoke_detector", "count");
    count.count = 3;
    at = fixturePositions(f, count);
    REQUIRE(at.size() == 3);
    count.count = 0;
    CHECK(fixturePositions(f, count).empty());

    FixtureSet point = setOf("cf4", "smoke_detector", "point");
    at = fixturePositions(f, point);
    REQUIRE(at.size() == 1);
    point.at = PlanXY{1.0, 3.0};
    at = fixturePositions(f, point);
    REQUIRE(at.size() == 1);
    CHECK(at[0].x == 1.0);
    point.at = PlanXY{9.0, 9.0};
    CHECK(fixturePositions(f, point).empty());

    FixtureSet gone = setOf("cf5", "downlight", "grid");
    gone.room = "r9";
    CHECK(fixturePositions(f, gone).empty());
}

TEST_CASE("grid and edge layouts stop at the most places a set may have and the build says so", "[core][fixtures][build]")
{
    Project p = office();
    for (Point& point : p.plan.floors[0].points) {
        point.x *= 10.0;
        point.y *= 10.0;
    }
    const Floor& f = p.plan.floors[0];

    FixtureSet grid = setOf("cf1", "supply_vent", "grid");
    grid.spacing = 0.1;
    CHECK(fixturePositions(f, grid).size() == static_cast<std::size_t>(kMaxFixturePlaces));
    CHECK(fixturePositionsCapped(f, grid));

    FixtureSet edge = setOf("cf2", "supply_vent", "edge");
    edge.spacing = 0.1;
    edge.edgeOffset = 0.5;
    CHECK(fixturePositions(f, edge).size() == static_cast<std::size_t>(kMaxFixturePlaces));
    CHECK(fixturePositionsCapped(f, edge));

    FixtureSet few = setOf("cf3", "supply_vent", "grid");
    few.spacing = 5.0;
    CHECK(fixturePositions(f, few).size() < static_cast<std::size_t>(kMaxFixturePlaces));
    CHECK_FALSE(fixturePositionsCapped(f, few));

    FixtureSet most = setOf("cf4", "supply_vent", "count");
    most.count = kMaxFixturePlaces;
    CHECK(fixturePositions(f, most).size() == static_cast<std::size_t>(kMaxFixturePlaces));
    CHECK_FALSE(fixturePositionsCapped(f, most));

    p.plan.floors[0].fixtures = {grid, edge, few, most};
    const BuildPlan plan = makeBuildPlan(p, {});
    CHECK(planHas(plan, "fixture_places_capped", "cf1"));
    CHECK(planHas(plan, "fixture_places_capped", "cf2"));
    CHECK_FALSE(planHas(plan, "fixture_places_capped", "cf3"));
    CHECK_FALSE(planHas(plan, "fixture_places_capped", "cf4"));
    REQUIRE(partOf(plan, "cf1"));
    CHECK(partOf(plan, "cf1")->prisms.size() == static_cast<std::size_t>(kMaxFixturePlaces));
}

TEST_CASE("the fixture commands refuse an unknown kind", "[core][fixtures][commands]")
{
    Project p = office();
    AddFixtureSetCommand add("f1", setOf("", "chandelier", "grid"));
    CHECK(add.apply(p).code == ErrorCode::InvalidValue);
    AddFixtureSetCommand good("f1", setOf("", "supply_vent", "grid"));
    test::requireOk(good.apply(p));
    CHECK(good.newFixtureSetId().rfind("cf", 0) == 0);
    FixtureSet changed = p.plan.floors[0].fixtures[0];
    changed.kind = "chandelier";
    CHECK(SetFixtureSetCommand(good.newFixtureSetId(), changed).apply(p).code == ErrorCode::InvalidValue);
    changed.kind = "return_vent";
    test::requireOk(SetFixtureSetCommand(good.newFixtureSetId(), changed).apply(p));
}

TEST_CASE("a bare bulb hangs below the ceiling and lights almost all round", "[core][fixtures][build]")
{
    Project p = office();
    FixtureSet set = setOf("cf1", "bare_bulb", "point");
    set.at = PlanXY{2.0, 2.0};
    p.plan.floors[0].fixtures.push_back(set);
    BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partOf(plan, "cf1");
    REQUIRE(part);
    REQUIRE(part->prisms.size() == 2);
    CHECK(part->prisms[0].bottom == Approx(2.8));
    CHECK(part->prisms[0].top == Approx(3.0));
    CHECK(part->prisms[1].top == Approx(2.8));
    CHECK(part->prisms[1].bottom == Approx(2.797));
    CHECK(part->prisms[1].slot == "Light_Bulb");
    REQUIRE(plan.spotLights[0].size() == 1);
    const SpotLight& spot = plan.spotLights[0][0];
    // 10 W is 1000 lm, within the room's share for one bulb, so 75 Blender watts.
    CHECK(spot.power == Approx(75.0));
    CHECK(spot.power == Approx(blenderWatts(fixtureLumens(findFixtureKind("bare_bulb")->defaultPower(), roomArea(p), 1))));
    CHECK(spot.angle == findFixtureKind("bare_bulb")->lightAngle());
    CHECK(spot.position.z == Approx(2.79));
    CHECK(spot.facing == Vec3{0.0, 0.0, -1.0});
}

TEST_CASE("downlights hang from the ceiling and give a spot light each", "[core][fixtures][build]")
{
    Project p = office();
    FixtureSet set = setOf("cf1", "downlight", "grid");
    set.power = 6.0;
    p.plan.floors[0].fixtures.push_back(set);
    BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partOf(plan, "cf1");
    REQUIRE(part);
    CHECK(part->object == "f1_cf1_Fixtures");
    REQUIRE(part->prisms.size() == 18);
    CHECK(part->prisms[1].slot == "Light_Bulb");
    CHECK(part->prisms[0].slot != "Light_Bulb");
    CHECK(part->prisms[0].bottom == Approx(2.98));
    CHECK(part->prisms[0].top == Approx(3.0));
    REQUIRE(plan.spotLights[0].size() == 9);
    const SpotLight& spot = plan.spotLights[0][0];
    CHECK(spot.id == "cf1");
    // 6 W would be 600 lm each; nine share the room at 150 lm a square metre, so each gives less.
    CHECK(spot.power == Approx(blenderWatts(fixtureLumens(6.0, roomArea(p), 9))));
    CHECK(spot.power < blenderWatts(600.0));
    CHECK(spot.position.x == Approx(0.8));
    CHECK(spot.position.y == Approx(-0.8));
    CHECK(spot.position.z == Approx(2.97));
    CHECK(spot.facing == Vec3{0.0, 0.0, -1.0});

    p.plan.floors[0].rooms[0].falseCeiling = FalseCeiling{};
    plan = makeBuildPlan(p, {});
    part = partOf(plan, "cf1");
    REQUIRE(part);
    CHECK(part->prisms[0].bottom == Approx(2.68));
    CHECK(part->prisms[0].top == Approx(2.75));
    CHECK(plan.spotLights[0][0].position.z == Approx(2.67));
}

TEST_CASE("an office with a grid of vents and sprinklers has no lights and fits the job schema", "[core][fixtures][build]")
{
    Project p = office();
    p.plan.floors[0].rooms[0].falseCeiling = FalseCeiling{};
    FixtureSet vents = setOf("cf1", "supply_vent", "grid");
    vents.spacing = 2.0;
    FixtureSet sprinklers = setOf("cf2", "sprinkler", "grid");
    sprinklers.spacing = 2.4;
    sprinklers.edgeOffset = 0.9;
    p.plan.floors[0].fixtures = {vents, sprinklers};
    test::requireOk(checkPlan(p.plan));
    const BuildPlan plan = makeBuildPlan(p, {});
    REQUIRE(partOf(plan, "cf1"));
    REQUIRE(partOf(plan, "cf2"));
    CHECK(plan.spotLights[0].empty());
    CHECK(partOf(plan, "cf1")->prisms.size() == fixturePositions(p.plan.floors[0], vents).size());
    CHECK(partOf(plan, "cf2")->prisms[0].top == Approx(2.7));

    test::TempDir tmp("fixtures-office");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    CHECK_FALSE(job["params"]["floors"][0].contains("spot_lights"));
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("a fixture set of an unknown kind or a missing room is reported and left out", "[core][fixtures][build]")
{
    Project p = office();
    FixtureSet odd = setOf("cf1", "chandelier", "grid");
    FixtureSet lost = setOf("cf2", "downlight", "grid");
    lost.room = "r9";
    p.plan.floors[0].fixtures = {odd, lost};
    const BuildPlan plan = makeBuildPlan(p, {});
    CHECK(planHas(plan, "fixture_kind_unknown", "cf1"));
    CHECK(planHas(plan, "fixture_room_missing", "cf2"));
    CHECK_FALSE(partOf(plan, "cf1"));
    CHECK_FALSE(partOf(plan, "cf2"));
}

TEST_CASE("a fixture set swaps for a library asset at every fixture and keeps its lights", "[core][fixtures][partasset][build]")
{
    Project p = office();
    p.plan.floors[0].fixtures.push_back(setOf("cf1", "downlight", "grid"));
    const std::vector<PartAssetRoleOf> roles = partAssetRolesFor(p.plan, "cf1");
    REQUIRE(std::any_of(roles.begin(), roles.end(), [](const PartAssetRoleOf& r) { return r.role.role == "fixture"; }));
    test::requireOk(SetPartAssetCommand("cf1", "fixture", kit("downlight_kit")).apply(p));

    const BuildPlan swapped = makeBuildPlan(p, fixtureLibrary());
    CHECK_FALSE(partOf(swapped, "cf1"));
    const std::vector<PartAssetPlacement> placed = placementsOf(swapped, "cf1");
    REQUIRE(placed.size() == 9);
    CHECK(placed[0].kind == "ceiling_fixture");
    CHECK(placed[0].role == "fixture");
    CHECK(placed[0].object == "f1_cf1_Fixture_01");
    CHECK(placed[0].build.location.z == Approx(2.98));
    CHECK(swapped.spotLights[0].size() == 9);

    test::TempDir tmp("fixtures-swap");
    const Json job = makeBuildJob(p, swapped, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    CHECK(job["params"]["floors"][0].contains("part_assets"));
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("a fixture set falls back to Plynth's fixtures when its asset is missing or cannot fit", "[core][fixtures][partasset][build]")
{
    Project p = office();
    p.plan.floors[0].rooms[0].falseCeiling = FalseCeiling{};
    p.plan.floors[0].fixtures.push_back(setOf("cf1", "supply_vent", "grid"));
    const BuildPlan bare = makeBuildPlan(p, fixtureLibrary());
    const BuildPart* plain = partOf(bare, "cf1");
    REQUIRE(plain);

    p.plan.floors[0].fixtures[0].asset = kit("gone");
    BuildPlan fallen = makeBuildPlan(p, fixtureLibrary());
    CHECK(planHas(fallen, "missing_asset", "cf1"));
    CHECK(placementsOf(fallen, "cf1").empty());
    REQUIRE(partOf(fallen, "cf1"));
    CHECK(*partOf(fallen, "cf1") == *plain);

    p.plan.floors[0].fixtures[0].asset = kit("huge_kit");
    fallen = makeBuildPlan(p, fixtureLibrary());
    CHECK(planHas(fallen, "part_asset_cannot_fit", "cf1"));
    CHECK(placementsOf(fallen, "cf1").empty());
    REQUIRE(partOf(fallen, "cf1"));
    CHECK(*partOf(fallen, "cf1") == *plain);
}

TEST_CASE("downlights go into the gameplay data as spot lights with their room", "[core][fixtures][gameplay]")
{
    Project p = office();
    FixtureSet set = setOf("cf1", "downlight", "grid");
    set.power = 6.0;
    p.plan.floors[0].fixtures.push_back(set);
    LightMarker marker;
    marker.id = "l1";
    marker.x = 2.0;
    marker.y = 2.0;
    marker.z = 2.5;
    p.plan.floors[0].lights = {marker};
    const BuildPlan plan = makeBuildPlan(p, {});
    REQUIRE(plan.spotLights[0].size() == 9);
    const SpotLight& first = plan.spotLights[0][0];

    const std::vector<GameplayLight> spots = planSpotLights(p.plan, plan.spotLights);
    REQUIRE(spots.size() == 9);
    CHECK(spots[0].id == "cf1");
    CHECK(spots[0].floor == "f1");
    CHECK(spots[0].room == std::optional<Id>("r1"));
    CHECK(spots[0].position == first.position);
    CHECK_FALSE(spots[0].strip.has_value());
    REQUIRE(spots[0].spot.has_value());
    CHECK(*spots[0].spot == GameplaySpot{first.facing, first.angle, first.power, first.colour});

    const Json json = gameplayJsonOf(p, plan, true);
    REQUIRE(json["lights"].size() == 10);
    CHECK(json["lights"][0]["kind"] == "ceiling");
    CHECK_FALSE(json["lights"][0].contains("angle"));
    const Json& light = json["lights"][1];
    CHECK(light["kind"] == "spot");
    CHECK(light["id"] == "cf1");
    CHECK(light["room"] == "r1");
    CHECK(light["position"][0].get<double>() == Approx(0.8));
    CHECK(light["position"][1].get<double>() == Approx(-0.8));
    CHECK(light["position"][2].get<double>() == Approx(2.97));
    CHECK(light["facing"] == Json::array({0.0, 0.0, -1.0}));
    CHECK(light["angle"].get<double>() == first.angle);
    CHECK(light["power"].get<double>() == first.power);
    CHECK(light["colour"][1].get<double>() == first.colour.y);
    CHECK_FALSE(light.contains("start"));
    CHECK_FALSE(light.contains("width"));
    const std::string problem = test::schemaProblem("gameplay.schema.json", nlohmann::json::parse(json.dump()));
    INFO(problem);
    CHECK(problem.empty());

    // A spot without its cone, a spot with strip ends, or a marker with a cone is refused.
    Json noAngle = json;
    noAngle["lights"][1].erase("angle");
    CHECK(test::schemaProblem("gameplay.schema.json", nlohmann::json::parse(noAngle.dump())) != "");
    Json withEnds = json;
    withEnds["lights"][1]["start"] = Json::array({0.0, 0.0, 0.0});
    CHECK(test::schemaProblem("gameplay.schema.json", nlohmann::json::parse(withEnds.dump())) != "");
    Json markerWithCone = json;
    markerWithCone["lights"][0]["angle"] = 60.0;
    CHECK(test::schemaProblem("gameplay.schema.json", nlohmann::json::parse(markerWithCone.dump())) != "");
}

TEST_CASE("a plan without lighting fixtures gives the same gameplay data as before", "[core][fixtures][gameplay]")
{
    Project p = office();
    LightMarker marker;
    marker.id = "l1";
    marker.x = 2.0;
    marker.y = 2.0;
    marker.z = 2.5;
    p.plan.floors[0].lights = {marker};
    BuildPlan plan = makeBuildPlan(p, {});
    CHECK(planSpotLights(p.plan, plan.spotLights).empty());
    CHECK(gameplayJsonOf(p, plan, true).dump() == gameplayJsonOf(p, plan, false).dump());

    // Vents and sprinklers give no light either.
    p.plan.floors[0].fixtures = {setOf("cf1", "supply_vent", "grid"), setOf("cf2", "sprinkler", "grid")};
    plan = makeBuildPlan(p, {});
    CHECK(planSpotLights(p.plan, plan.spotLights).empty());
    const Json json = gameplayJsonOf(p, plan, true);
    CHECK(json.dump() == gameplayJsonOf(p, plan, false).dump());
    REQUIRE(json["lights"].size() == 1);
    CHECK(json["lights"][0]["kind"] == "ceiling");
}

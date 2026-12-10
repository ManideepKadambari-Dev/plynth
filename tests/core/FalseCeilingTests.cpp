#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildFinish.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/CeilingFixtures.h>
#include <plynth/core/FalseCeilings.h>
#include <plynth/core/Items.h>
#include <plynth/core/PartAssets.h>
#include <plynth/core/commands/FalseCeilingCommands.h>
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

// The square project with its inside as room r1 (floor 0.1 to 3.9 each way, ceiling 3 metres).
Project livingRoom()
{
    Project p = test::squareProjectWithWalls();
    Room room;
    room.id = "r1";
    room.walls = {"w1", "w2", "w3", "w4"};
    p.plan.floors[0].rooms.push_back(room);
    return p;
}

// A false ceiling of a style with the default values.
FalseCeiling ceilingOf(const std::string& style)
{
    FalseCeiling c;
    c.style = style;
    return c;
}

// A grid of downlights in room r1.
FixtureSet downlights()
{
    FixtureSet set;
    set.id = "cf1";
    set.room = "r1";
    return set;
}

// A library with a false ceiling sized for the square room, a downlight and one far too big for anything.
BuildAssetSource ceilingLibrary()
{
    return [](std::string_view id) -> std::optional<BuildAssetState> {
        const std::filesystem::path path = "C:/library/items/kit/asset.blend";
        const auto sized = [&](double w, double d, double h) { return BuildAssetState{path, false, "", {}, ItemSize{w, d, h}}; };
        if (id == "ceiling_kit") return sized(3.8, 3.8, 0.3);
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

// The parts of a kind on the first floor.
std::vector<BuildPart> partsOf(const BuildPlan& plan, const std::string& kind)
{
    std::vector<BuildPart> out;
    for (const BuildPart& part : plan.floorParts.at(0)) {
        if (part.kind == kind) out.push_back(part);
    }
    return out;
}

// Whether the build plan lists a problem with this code about an object.
bool planHas(const BuildPlan& plan, const std::string& code, const Id& object)
{
    return std::any_of(plan.problems.begin(), plan.problems.end(),
                       [&](const BuildProblem& p) { return p.code == code && p.object == object; });
}

// The lowest bottom of a part's prisms.
double lowestOf(const BuildPart& part)
{
    double low = 1e300;
    for (const PartPrism& prism : part.prisms) low = std::min(low, prism.bottom);
    return low;
}

// The highest top of a part's prisms.
double highestOf(const BuildPart& part)
{
    double high = -1e300;
    for (const PartPrism& prism : part.prisms) high = std::max(high, prism.top);
    return high;
}

}

TEST_CASE("the built in false ceiling styles are registered with the fields they use", "[core][falseceiling]")
{
    std::vector<std::string> ids;
    for (const FalseCeilingStyle* style : allFalseCeilingStyles()) ids.emplace_back(style->id());
    CHECK(ids == std::vector<std::string>{"flat", "stepped", "cove", "coffered"});
    const FalseCeilingStyle* cove = findFalseCeilingStyle("cove");
    REQUIRE(cove);
    CHECK(cove->usesBorder());
    CHECK(cove->usesStep());
    CHECK(cove->usesCoveLight());
    CHECK_FALSE(cove->usesCofferSize());
    CHECK_FALSE(findFalseCeilingStyle("flat")->usesBorder());
    CHECK(findFalseCeilingStyle("coffered")->usesCofferSize());
}

TEST_CASE("the false ceiling defaults are valid", "[core][falseceiling][contract433]")
{
    CHECK(checkFalseCeilingValues(FalseCeiling{}, "").ok());
    CHECK(FalseCeiling{}.style == "flat");
    CHECK(findFalseCeilingStyle("No Such") == nullptr);
}

TEST_CASE("false ceiling values are checked by the plan rules", "[core][falseceiling]")
{
    FalseCeiling c;
    c.drop = 0.0;
    CHECK(checkFalseCeilingValues(c, "/r").where == "/r/drop");
    c = FalseCeiling{};
    c.style = "Cove Style";
    CHECK_FALSE(checkFalseCeilingValues(c, "").ok());
    c = ceilingOf("stepped");
    c.step = 0.3;
    c.drop = 0.3;
    CHECK_FALSE(checkFalseCeilingValues(c, "").ok());
    c.drop = 0.5;
    CHECK(checkFalseCeilingValues(c, "").ok());
    c.cofferSize = 0.1;
    CHECK_FALSE(checkFalseCeilingValues(c, "").ok());
    c = FalseCeiling{};
    c.material = "bad name";
    CHECK_FALSE(checkFalseCeilingValues(c, "").ok());
    CHECK(checkFalseCeilingValues(ceilingOf("no_such_style"), "").ok());
}

TEST_CASE("SetFalseCeilingCommand sets, clears, refuses and undoes", "[core][falseceiling][commands]")
{
    Project p = livingRoom();
    SetFalseCeilingCommand set("r1", ceilingOf("cove"));
    test::requireOk(set.apply(p));
    REQUIRE(p.plan.floors[0].rooms[0].falseCeiling);
    CHECK(p.plan.floors[0].rooms[0].falseCeiling->style == "cove");
    CHECK(set.changes() == (Change::Rooms | Change::Items));
    CHECK(set.floorId() == "f1");
    test::requireOk(checkPlan(p.plan));
    set.undo(p);
    CHECK_FALSE(p.plan.floors[0].rooms[0].falseCeiling);

    CHECK(SetFalseCeilingCommand("r1", ceilingOf("dome")).apply(p).code == ErrorCode::InvalidValue);
    FalseCeiling deep = ceilingOf("flat");
    deep.drop = 1.5;
    CHECK(SetFalseCeilingCommand("r1", deep).apply(p).code == ErrorCode::InvalidValue);
    CHECK(SetFalseCeilingCommand("r9", ceilingOf("flat")).apply(p).code == ErrorCode::NotFound);

    test::requireOk(SetFalseCeilingCommand("r1", ceilingOf("flat")).apply(p));
    SetFalseCeilingCommand clear("r1", std::nullopt);
    test::requireOk(clear.apply(p));
    CHECK_FALSE(p.plan.floors[0].rooms[0].falseCeiling);
    clear.undo(p);
    CHECK(p.plan.floors[0].rooms[0].falseCeiling);

    SetFalseCeilingCommand first("r1", ceilingOf("stepped"), 7);
    FalseCeiling later = ceilingOf("stepped");
    later.border = 0.9;
    SetFalseCeilingCommand second("r1", later, 7);
    CHECK(first.mergeWith(second));
    CHECK_FALSE(first.mergeWith(SetFalseCeilingCommand("r1", later, 8)));
}

TEST_CASE("roomCeilingUnderside drives the item height check", "[core][falseceiling]")
{
    Project p = livingRoom();
    Floor& f = p.plan.floors[0];
    Item wardrobe;
    wardrobe.id = "i1";
    wardrobe.asset = "wardrobe";
    wardrobe.x = 2.0;
    wardrobe.y = 2.0;
    wardrobe.size = {1.0, 0.6, 2.8};
    f.items.push_back(wardrobe);
    const auto tooTall = [&f]() {
        const std::vector<ItemProblem> found = checkItem(f, f.items[0]);
        return std::any_of(found.begin(), found.end(), [](const ItemProblem& p) { return p.kind == ItemProblemKind::TooTall; });
    };
    CHECK_FALSE(tooTall());
    f.rooms[0].falseCeiling = ceilingOf("flat");
    CHECK(roomCeilingUnderside(f, f.rooms[0]) == Approx(2.7));
    CHECK(tooTall());
    f.items[0].size.height = 2.6;
    CHECK_FALSE(tooTall());
}

TEST_CASE("a light above a false ceiling comes down by the drop", "[core][falseceiling]")
{
    Project p = livingRoom();
    Floor& f = p.plan.floors[0];
    LightMarker light;
    light.id = "lt1";
    light.room = "r1";
    light.x = 2.0;
    light.y = 2.0;
    light.z = 2.9;
    f.lights.push_back(light);
    CHECK(floorLights(f, 0.0)[0].location.z == Approx(2.9));
    f.rooms[0].falseCeiling = ceilingOf("flat");
    CHECK(floorLights(f, 0.0)[0].location.z == Approx(2.6));
    f.lights[0].z = 1.5;
    CHECK(floorLights(f, 0.0)[0].location.z == Approx(1.5));
}

TEST_CASE("a flat false ceiling is one board at the underside with holes for the downlights", "[core][falseceiling][build]")
{
    Project p = livingRoom();
    p.plan.floors[0].rooms[0].falseCeiling = ceilingOf("flat");
    std::vector<BuildPart> parts = partsOf(makeBuildPlan(p, {}), "false_ceiling");
    REQUIRE(parts.size() == 1);
    CHECK(parts[0].object == "f1_r1_FalseCeiling");
    CHECK(parts[0].id == "r1");
    REQUIRE(parts[0].prisms.size() == 1);
    CHECK(parts[0].prisms[0].bottom == Approx(2.7));
    CHECK(parts[0].prisms[0].top == Approx(2.72));
    CHECK(parts[0].prisms[0].holes.empty());

    p.plan.floors[0].fixtures.push_back(downlights());
    parts = partsOf(makeBuildPlan(p, {}), "false_ceiling");
    REQUIRE(parts.size() == 1);
    REQUIRE(parts[0].prisms.size() == 1);
    CHECK(parts[0].prisms[0].holes.size() == fixturePositions(p.plan.floors[0], downlights()).size());

    FixtureSet smoke;
    smoke.id = "cf2";
    smoke.room = "r1";
    smoke.kind = "smoke_detector";
    smoke.layout = "point";
    p.plan.floors[0].fixtures = {smoke};
    parts = partsOf(makeBuildPlan(p, {}), "false_ceiling");
    REQUIRE(parts.size() == 1);
    CHECK(parts[0].prisms[0].holes.empty());
}

TEST_CASE("stepped, cove and coffered ceilings raise their middle by the step", "[core][falseceiling][build]")
{
    Project p = livingRoom();
    p.plan.floors[0].rooms[0].falseCeiling = ceilingOf("stepped");
    BuildPlan plan = makeBuildPlan(p, {});
    std::vector<BuildPart> parts = partsOf(plan, "false_ceiling");
    REQUIRE(parts.size() == 1);
    CHECK(parts[0].prisms.size() == 2);
    CHECK(lowestOf(parts[0]) == Approx(2.7));
    CHECK(highestOf(parts[0]) == Approx(2.82));
    CHECK(plan.stripLights[0].empty());

    p.plan.floors[0].rooms[0].falseCeiling = ceilingOf("cove");
    plan = makeBuildPlan(p, {});
    parts = partsOf(plan, "false_ceiling");
    REQUIRE(parts.size() == 1);
    CHECK(parts[0].prisms.size() == 3);
    REQUIRE(plan.stripLights[0].size() == 4);
    for (const StripLight& light : plan.stripLights[0]) {
        CHECK(light.id == "r1");
        CHECK(light.start.z == Approx(2.73));
        CHECK(light.facing.z > 0.0);
        CHECK(light.power > 0.0);
    }
    p.plan.floors[0].rooms[0].falseCeiling->coveLight = false;
    CHECK(makeBuildPlan(p, {}).stripLights[0].empty());

    FalseCeiling coffered = ceilingOf("coffered");
    coffered.cofferSize = 0.8;
    p.plan.floors[0].rooms[0].falseCeiling = coffered;
    parts = partsOf(makeBuildPlan(p, {}), "false_ceiling");
    REQUIRE(parts.size() == 1);
    CHECK(parts[0].prisms.size() >= 3);
    CHECK(highestOf(parts[0]) == Approx(2.82));
}

TEST_CASE("a living room with a cove ceiling and downlights builds and fits the job schema", "[core][falseceiling][fixtures][build]")
{
    Project p = livingRoom();
    p.plan.floors[0].rooms[0].falseCeiling = ceilingOf("cove");
    p.plan.floors[0].fixtures.push_back(downlights());
    test::requireOk(checkPlan(p.plan));
    const BuildPlan plan = makeBuildPlan(p, {});
    CHECK_FALSE(partsOf(plan, "false_ceiling").empty());
    CHECK_FALSE(partsOf(plan, "ceiling_fixture").empty());
    REQUIRE(plan.spotLights.size() == 1);
    REQUIRE(plan.spotLights[0].size() == 9);
    // Every downlight is in the raised middle, inside the band.
    for (const SpotLight& spot : plan.spotLights[0]) CHECK(spot.position.z == Approx(2.8 - 0.03));

    test::TempDir tmp("false-ceiling-job");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    const Json& floor = job["params"]["floors"][0];
    REQUIRE(floor.contains("spot_lights"));
    CHECK(floor["spot_lights"].size() == 9);
    CHECK(floor["strip_lights"].size() == 4);
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("a plan without false ceilings or fixtures builds the same job as before", "[core][falseceiling][fixtures][build]")
{
    Project p = livingRoom();
    const BuildPlan plan = makeBuildPlan(p, {});
    CHECK(partsOf(plan, "false_ceiling").empty());
    CHECK(partsOf(plan, "ceiling_fixture").empty());
    for (const std::vector<SpotLight>& spots : plan.spotLights) CHECK(spots.empty());
    test::TempDir tmp("false-ceiling-none");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    CHECK_FALSE(job["params"]["floors"][0].contains("spot_lights"));
    for (const PartMaker* maker : allPartMakers()) {
        if (maker->id() == "false_ceilings" || maker->id() == "ceiling_fixtures") CHECK_FALSE(maker->listedFor(p));
    }
}

TEST_CASE("a false ceiling with an unknown style or an open room is reported", "[core][falseceiling][build]")
{
    Project p = livingRoom();
    p.plan.floors[0].rooms[0].falseCeiling = ceilingOf("vaulted");
    BuildPlan plan = makeBuildPlan(p, {});
    CHECK(planHas(plan, "false_ceiling_style_unknown", "r1"));
    CHECK(partsOf(plan, "false_ceiling").size() == 1);

    p.plan.floors[0].rooms[0].walls = {"w1", "w2"};
    p.plan.floors[0].rooms[0].falseCeiling = ceilingOf("flat");
    plan = makeBuildPlan(p, {});
    CHECK(planHas(plan, "false_ceiling_room_open", "r1"));
    CHECK(partsOf(plan, "false_ceiling").empty());
}

TEST_CASE("a false ceiling swaps for a library asset over the room", "[core][falseceiling][partasset][build]")
{
    Project p = livingRoom();
    p.plan.floors[0].rooms[0].falseCeiling = ceilingOf("cove");
    const std::vector<PartAssetRoleOf> roles = partAssetRolesFor(p.plan, "r1");
    REQUIRE(std::any_of(roles.begin(), roles.end(), [](const PartAssetRoleOf& r) { return r.role.role == "false_ceiling"; }));
    test::requireOk(SetPartAssetCommand("r1", "false_ceiling", kit("ceiling_kit")).apply(p));

    const BuildPlan swapped = makeBuildPlan(p, ceilingLibrary());
    CHECK(partsOf(swapped, "false_ceiling").empty());
    CHECK(swapped.stripLights[0].empty());
    REQUIRE(swapped.partAssets[0].size() == 1);
    const PartAssetPlacement& placed = swapped.partAssets[0][0];
    CHECK(placed.part == "r1");
    CHECK(placed.kind == "false_ceiling");
    CHECK(placed.object == "f1_r1_FalseCeiling_01");
    CHECK(placed.build.location.z == Approx(2.7));
    CHECK(placed.build.scale.z == Approx(1.0));

    test::TempDir tmp("false-ceiling-swap");
    const Json job = makeBuildJob(p, swapped, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    CHECK(job["params"]["floors"][0].contains("part_assets"));
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("a false ceiling falls back to Plynth's when its asset is missing or cannot fit", "[core][falseceiling][partasset][build]")
{
    Project p = livingRoom();
    p.plan.floors[0].rooms[0].falseCeiling = ceilingOf("stepped");
    const std::vector<BuildPart> plain = partsOf(makeBuildPlan(p, ceilingLibrary()), "false_ceiling");
    REQUIRE(plain.size() == 1);

    p.plan.floors[0].rooms[0].falseCeiling->asset = kit("gone");
    BuildPlan fallen = makeBuildPlan(p, ceilingLibrary());
    CHECK(planHas(fallen, "missing_asset", "r1"));
    CHECK(fallen.partAssets[0].empty());
    CHECK(partsOf(fallen, "false_ceiling") == plain);

    p.plan.floors[0].rooms[0].falseCeiling->asset = kit("huge_kit");
    fallen = makeBuildPlan(p, ceilingLibrary());
    CHECK(planHas(fallen, "part_asset_cannot_fit", "r1"));
    CHECK(fallen.partAssets[0].empty());
    CHECK(partsOf(fallen, "false_ceiling") == plain);
}

TEST_CASE("a false ceiling asset cannot fit a room that is not a rectangle", "[core][falseceiling][partasset][build]")
{
    Project p = livingRoom();
    Floor& f = p.plan.floors[0];
    f.points = {{"p1", 0.0, 0.0, 0.0}, {"p2", 4.0, 0.0, 0.0}, {"p3", 4.0, 2.0, 0.0}, {"p5", 2.0, 2.0, 0.0},
                {"p6", 2.0, 4.0, 0.0}, {"p4", 0.0, 4.0, 0.0}};
    f.walls[2].from = "p3";
    f.walls[2].to = "p5";
    Wall w5 = f.walls[2];
    w5.id = "w5";
    w5.from = "p5";
    w5.to = "p6";
    Wall w6 = f.walls[2];
    w6.id = "w6";
    w6.from = "p6";
    w6.to = "p4";
    f.walls.push_back(w5);
    f.walls.push_back(w6);
    f.rooms[0].walls = {"w1", "w2", "w3", "w5", "w6", "w4"};
    f.rooms[0].falseCeiling = ceilingOf("flat");
    f.rooms[0].falseCeiling->asset = kit("ceiling_kit");
    const BuildPlan plan = makeBuildPlan(p, ceilingLibrary());
    CHECK(planHas(plan, "part_asset_cannot_fit", "r1"));
    CHECK(plan.partAssets[0].empty());
    CHECK(partsOf(plan, "false_ceiling").size() == 1);
}

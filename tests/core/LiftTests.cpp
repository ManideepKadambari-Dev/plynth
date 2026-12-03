#include "BuildFixtures.h"
#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/StairCores.h>
#include <plynth/core/Storeys.h>
#include <plynth/core/commands/StairCoreCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using Catch::Approx;

namespace {

// Three floors with the square room on the first and nothing on the others, ceiling 3 m, slab 0.2 m.
Project threeFloors()
{
    Project p = buildProject();
    p.plan.floors[0].items.clear();
    p.plan.floors[0].openings.clear();
    for (const char* id : {"f2", "f3"}) {
        Floor f;
        f.id = id;
        f.name = id;
        p.plan.floors.push_back(f);
    }
    return p;
}

// A 3 by 3 lift east of the square from the first to the third floor, its doors on the south side.
StairCore liftOutside()
{
    StairCore c;
    c.id = "sk1";
    c.outline = rectangleOutline(6.0, 0.0, 3.0, 3.0);
    c.fromFloor = "f1";
    c.toFloor = "f3";
    c.doorEdge = *doorEdgeForSide(c.outline, "south");
    c.kind = CoreKind::Lift;
    return c;
}

Project withLift()
{
    Project p = threeFloors();
    p.plan.stairCores.push_back(liftOutside());
    return p;
}

// The lift part of a floor of the build. Null when there is none.
const BuildPart* liftPart(const BuildPlan& plan, std::size_t floor)
{
    for (const BuildPart& part : plan.floorParts.at(floor)) {
        if (part.kind == "lift_shaft" && part.id == "sk1") return &part;
    }
    return nullptr;
}

// The prisms of a part whose slot starts with a name.
std::vector<PartPrism> prismsIn(const BuildPart& part, const std::string& slot)
{
    std::vector<PartPrism> out;
    for (const PartPrism& prism : part.prisms) {
        if (prism.slot.rfind(slot, 0) == 0) out.push_back(prism);
    }
    return out;
}

// Whether a part has a prism from bottom to top.
bool hasPrism(const BuildPart& part, double bottom, double top)
{
    return std::any_of(part.prisms.begin(), part.prisms.end(),
                       [&](const PartPrism& p) { return p.bottom == Approx(bottom) && p.top == Approx(top); });
}

}

TEST_CASE("the lift values of a core are checked", "[core][lift]")
{
    StairCore c = liftOutside();
    CHECK(checkStairCore(c).ok());
    c.pitDepth = 0.0;
    c.overrun = 0.0;
    CHECK(checkStairCore(c).ok());
    c.pitDepth = 3.5;
    CHECK(checkStairCore(c).code == ErrorCode::InvalidValue);
    c.pitDepth = 1.0;
    c.overrun = 7.0;
    CHECK(checkStairCore(c).code == ErrorCode::InvalidValue);
    c.overrun = -1.0;
    CHECK(checkStairCore(c).code == ErrorCode::InvalidValue);
}

TEST_CASE("the build copy of a lift has walls and plain doors but no rooms", "[core][lift]")
{
    const Project p = withLift();
    const Project built = withStairCores(p);
    CHECK(built.plan.floors[0].rooms.size() == p.plan.floors[0].rooms.size());
    CHECK(built.plan.floors[2].rooms.empty());
    for (const Floor& f : built.plan.floors) {
        const Opening* door = findOpening(f, "sk1_" + f.id + "_d");
        REQUIRE(door != nullptr);
        CHECK(door->type == OpeningType::Plain);
        CHECK(findWall(f, "sk1_" + f.id + "_w0") != nullptr);
    }
}

TEST_CASE("a lift also cuts the slab under its pit and the slab its overrun passes", "[core][lift]")
{
    Project p = withLift();
    p.plan.stairCores[0].fromFloor = "f2";
    CHECK(stairCoreShafts(p.plan, 0).size() == 1);
    CHECK(stairCoreShafts(p.plan, 1).size() == 1);
    CHECK(stairCoreShafts(p.plan, 2).size() == 1);

    p.plan.stairCores[0].pitDepth = 0.0;
    p.plan.stairCores[0].overrun = 0.0;
    CHECK(stairCoreShafts(p.plan, 0).empty());
    CHECK(stairCoreShafts(p.plan, 2).empty());

    p.plan.stairCores[0].kind = CoreKind::Stair;
    p.plan.stairCores[0].pitDepth = 1.2;
    p.plan.stairCores[0].overrun = 1.0;
    CHECK(stairCoreShafts(p.plan, 0).empty());
    CHECK(stairCoreShafts(p.plan, 1).size() == 1);
    CHECK(stairCoreShafts(p.plan, 2).empty());
}

TEST_CASE("a lift builds its pit and car at the foot, a door on every floor and its overrun at the top", "[core][lift]")
{
    const Project p = withLift();
    const BuildPlan plan = makeBuildPlan(p, BuildAssetSource{});
    REQUIRE(plan.floors.size() == 3);
    const std::vector<double> levels = floorElevations(p.plan);

    const BuildPart* foot = liftPart(plan, 0);
    REQUIRE(foot != nullptr);
    CHECK(foot->object == "f1_sk1_Lift");
    CHECK(hasPrism(*foot, -1.2 - 0.2, 0.0));
    CHECK(hasPrism(*foot, -1.2 - 0.2, -1.2));
    const std::vector<PartPrism> car = prismsIn(*foot, "Lift_Car");
    REQUIRE(car.size() == 1);
    CHECK(car[0].bottom == Approx(0.0));
    CHECK(car[0].top == Approx(2.4));
    CHECK(prismsIn(*foot, "Lift_Door").size() == 2);
    CHECK_FALSE(foot->collision.empty());

    const BuildPart* middle = liftPart(plan, 1);
    REQUIRE(middle != nullptr);
    CHECK(prismsIn(*middle, "Lift_Door").size() == 2);
    CHECK(prismsIn(*middle, "Lift_Car").empty());
    for (const PartPrism& prism : middle->prisms) CHECK(prism.bottom >= levels[1] - 1e-9);

    const BuildPart* head = liftPart(plan, 2);
    REQUIRE(head != nullptr);
    const double ceiling = levels[2] + 3.0;
    const double slabTop = plan.floors[2].slab.polygons.empty() ? ceiling : plan.floors[2].slab.top;
    CHECK(hasPrism(*head, slabTop, ceiling + 1.0));
    CHECK(hasPrism(*head, ceiling + 1.0, ceiling + 1.0 + kLiftLidThickness));
    if (!plan.floors[2].roofs.empty()) {
        CHECK(std::any_of(plan.roofCuts.begin(), plan.roofCuts.end(), [](const RoofCut& cut) { return cut.floor == "f3"; }));
    }

    for (const FloorBuild& f : plan.floors) {
        for (const RoomBuild& room : f.rooms) CHECK(room.id.rfind("sk1_", 0) != 0);
        const auto door = std::find_if(f.openings.begin(), f.openings.end(), [&](const OpeningBuild& o) { return o.id == "sk1_" + f.id + "_d"; });
        REQUIRE(door != f.openings.end());
        CHECK(door->type == OpeningType::Plain);
    }
    for (const BuildProblem& problem : plan.problems) CHECK(problem.code.rfind("stair_core", 0) != 0);
}

TEST_CASE("a lift without a car, pit or overrun leaves them out", "[core][lift]")
{
    Project p = withLift();
    p.plan.stairCores[0].car = false;
    p.plan.stairCores[0].pitDepth = 0.0;
    p.plan.stairCores[0].overrun = 0.0;
    const BuildPlan plan = makeBuildPlan(p, BuildAssetSource{});
    const BuildPart* foot = liftPart(plan, 0);
    REQUIRE(foot != nullptr);
    CHECK(prismsIn(*foot, "Lift_Car").empty());
    for (const PartPrism& prism : foot->prisms) CHECK(prism.bottom >= -1e-9);
    const BuildPart* head = liftPart(plan, 2);
    REQUIRE(head != nullptr);
    for (const PartPrism& prism : head->prisms) CHECK(prism.top <= floorElevations(p.plan)[2] + 3.0 + 1e-9);
}

TEST_CASE("a lift whose foot is above the first floor hangs its pit under the slab below", "[core][lift]")
{
    Project p = withLift();
    // Inside the square, so the slab above the first floor is under it.
    StairCore& lift = p.plan.stairCores[0];
    lift.outline = rectangleOutline(1.0, 1.0, 2.0, 2.0);
    lift.doorEdge = *doorEdgeForSide(lift.outline, "south");
    lift.fromFloor = "f2";
    const BuildPlan plan = makeBuildPlan(p, BuildAssetSource{});
    const std::vector<double> levels = floorElevations(p.plan);
    CHECK(liftPart(plan, 0) == nullptr);
    const BuildPart* foot = liftPart(plan, 1);
    REQUIRE(foot != nullptr);
    CHECK(hasPrism(*foot, levels[1] - 1.2 - 0.2, levels[1] - 0.2));
    const SlabBuild slab = slabBuild(withStairCores(p).plan, 0, levels);
    std::size_t holes = 0;
    for (const WorldPolygon& polygon : slab.polygons) holes += polygon.holes.size();
    CHECK(holes >= 1);
}

TEST_CASE("a stair core builds no lift parts", "[core][lift][stair_cores]")
{
    Project p = withLift();
    p.plan.stairCores[0].kind = CoreKind::Stair;
    const BuildPlan plan = makeBuildPlan(p, BuildAssetSource{});
    for (const std::vector<BuildPart>& parts : plan.floorParts) {
        for (const BuildPart& part : parts) CHECK(part.kind != "lift_shaft");
    }
    CHECK(plan.floors[0].openings.at(0).type == OpeningType::Door);
}

TEST_CASE("lift commands change the kind and undo", "[core][lift][commands]")
{
    Project p = threeFloors();
    StairCore core = liftOutside();
    core.kind = CoreKind::Stair;
    AddStairCoreCommand add(core);
    requireOk(add.apply(p));
    const Plan before = p.plan;
    StairCore values = p.plan.stairCores[0];
    values.kind = CoreKind::Lift;
    values.pitDepth = 1.5;
    SetStairCoreCommand set(values.id, values);
    requireOk(set.apply(p));
    CHECK(p.plan.stairCores[0].kind == CoreKind::Lift);
    CHECK(planToJson(p.plan)["stair_cores"][0]["kind"] == "lift");
    set.undo(p);
    CHECK(p.plan == before);
    values.overrun = 9.0;
    CHECK(SetStairCoreCommand(values.id, values).apply(p).code == ErrorCode::InvalidValue);
}

TEST_CASE("the build job of a lift fits the job schema", "[core][lift][json]")
{
    const Project p = withLift();
    const BuildPlan plan = makeBuildPlan(p, BuildAssetSource{});
    TempDir tmp("lift-job");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    const std::string problem = schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

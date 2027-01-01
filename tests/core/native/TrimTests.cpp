#include "../BuildFixtures.h"
#include "../TestSupport.h"
#include "StepTestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/native/NativeBuild.h>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <map>
#include <set>
#include <string>

using namespace plynth;

namespace {

// A sweep of a regular polygon profile of count points, radius 0.05, along a straight path of two points 2 m apart.
Sweep prismSweep(int count)
{
    Sweep sweep;
    for (const double x : {0.0, 2.0}) {
        std::vector<Vec3> ring;
        for (int k = 0; k < count; ++k) {
            const double a = 2.0 * 3.14159265358979 * k / count;
            ring.push_back({x, 0.05 * std::cos(a), 1.0 + 0.05 * std::sin(a)});
        }
        sweep.sections.push_back(ring);
    }
    return sweep;
}

// A plan with one floor that has one trim entry of a kind made of the sweeps.
BuildPlan trimPlan(const std::vector<Sweep>& sweeps)
{
    BuildPlan plan;
    FloorBuild floor;
    floor.id = "f1";
    plan.floors.push_back(floor);
    FloorFinish finish;
    finish.floor = "f1";
    TrimBuild trim;
    trim.kind = TrimKind::Skirting;
    trim.sweeps = sweeps;
    finish.trim.push_back(trim);
    finish.trimSlot = "Trim";
    plan.finish.push_back(finish);
    return plan;
}

NativeBuildContext contextFor(const BuildPlan& plan, NativeBuildInput& input)
{
    input.plan = &plan;
    NativeBuildContext context;
    context.input = &input;
    return context;
}

}

TEST_CASE("the trim step makes one object of the sweeps of an entry, named as the job names it", "[core][native][trim]") {
    const BuildPlan plan = trimPlan({prismSweep(4)});
    NativeBuildInput input;
    NativeBuildContext context = contextFor(plan, input);
    REQUIRE(test::runStep("trim", context).ok());
    REQUIRE(context.objects.size() == 1);
    const NativeWorkObject& object = context.objects[0];
    CHECK(object.object == "f1_Skirting");
    CHECK(object.kind == "trim");
    CHECK(object.id == "f1");
    CHECK(object.floor == "f1");
    CHECK(object.mesh.uvs.size() == 1);
    CHECK(object.mesh.uvs[0].size() == object.mesh.positions.size());
    REQUIRE(object.mesh.submeshes.size() == 1);
    CHECK(object.mesh.submeshes[0].slot == "Trim");
    // Four side quads and two quad caps, two triangles each.
    CHECK(meshTriangles(object.mesh) == 12);
    CHECK(context.problems.empty());
    CHECK_FALSE(object.bevel);
}

TEST_CASE("the end faces of a many sided profile are split by their best triangles", "[core][native][trim]") {
    const BuildPlan plan = trimPlan({prismSweep(8)});
    NativeBuildInput input;
    NativeBuildContext context = contextFor(plan, input);
    REQUIRE(test::runStep("trim", context).ok());
    REQUIRE(context.objects.size() == 1);
    // Eight side quads (16 triangles) and two caps of six triangles.
    CHECK(meshTriangles(context.objects[0].mesh) == 28);
}

TEST_CASE("two sweeps of an entry share one object and an unusable sweep gives trim_failed and no object", "[core][native][trim]") {
    {
        const BuildPlan plan = trimPlan({prismSweep(4), prismSweep(4)});
        NativeBuildInput input;
        NativeBuildContext context = contextFor(plan, input);
        REQUIRE(test::runStep("trim", context).ok());
        REQUIRE(context.objects.size() == 1);
        CHECK(meshTriangles(context.objects[0].mesh) == 24);
    }
    Sweep bad = prismSweep(4);
    bad.sections.pop_back();
    const BuildPlan plan = trimPlan({prismSweep(4), bad});
    NativeBuildInput input;
    NativeBuildContext context = contextFor(plan, input);
    REQUIRE(test::runStep("trim", context).ok());
    CHECK(context.objects.empty());
    REQUIRE(context.problems.size() == 1);
    CHECK(context.problems[0].code == "trim_failed");
    CHECK(context.problems[0].severity == BuildSeverity::Warning);
    CHECK(context.problems[0].message == "The skirting f1_Skirting could not be built: A sweep needs at least two sections.");
    CHECK(context.problems[0].floor == "f1");
    CHECK(context.problems[0].object == "f1");
    CHECK(context.problems[0].step == "trim");
}

TEST_CASE("an entry whose sweeps give no face is left out without a warning", "[core][native][trim]") {
    const BuildPlan plan = trimPlan({});
    NativeBuildInput input;
    NativeBuildContext context = contextFor(plan, input);
    REQUIRE(test::runStep("trim", context).ok());
    CHECK(context.objects.empty());
    CHECK(context.problems.empty());
}

TEST_CASE("railings and guards are objects of their stair with their kind, so their collision finds them", "[core][native][trim]") {
    BuildPlan plan = trimPlan({});
    StairRailing rail;
    rail.stair = "s1";
    rail.floor = "f1";
    rail.kind = "railing";
    rail.sweeps = {prismSweep(4)};
    StairRailing guard = rail;
    guard.kind = "guard";
    plan.finish[0].railings = {rail, guard};
    plan.finish[0].railingSlot = "Railing";
    CollisionShape shape;
    shape.kind = CollisionTargetKind::Railing;
    shape.id = "s1";
    shape.pieces.push_back(CollisionPiece{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}, 0.0, 1.0});
    plan.collision.push_back({shape});
    NativeBuildInput input;
    NativeBuildContext context = contextFor(plan, input);
    REQUIRE(test::runStep("trim", context).ok());
    REQUIRE(context.objects.size() == 2);
    CHECK(context.objects[0].object == "f1_s1_Railing");
    CHECK(context.objects[0].kind == "railing");
    CHECK(context.objects[0].id == "s1");
    CHECK(context.objects[1].object == "f1_s1_Guard");
    CHECK(context.objects[1].kind == "guard");
    REQUIRE(test::runStep("collision", context).ok());
    for (const BuildProblem& p : context.problems) CHECK(p.code != "collision_failed");
    CHECK(context.objects[0].collision.size() == 1);
}


#include "BuildFixtures.h"
#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/Build.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/ExportGroups.h>
#include <plynth/core/Shells.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using Catch::Approx;

namespace {

// A circle of points on the plan.
std::vector<PlanXY> circleOutline(double cx, double cy, double radius, int count = 48)
{
    std::vector<PlanXY> out;
    for (int k = 0; k < count; ++k) {
        const double a = 2.0 * std::numbers::pi * k / count;
        out.push_back({cx + radius * std::cos(a), cy + radius * std::sin(a)});
    }
    return out;
}

// An opening of a shell.
ShellOpening openingOf(const std::string& id, OpeningType type, double angle, double width, double height, double sill = 0.0)
{
    ShellOpening o;
    o.id = id;
    o.type = type;
    o.angle = angle;
    o.width = width;
    o.height = height;
    o.sill = sill;
    return o;
}

// A shell round (cx, cy).
Shell shellOf(const std::string& type, double radius, double rise, std::vector<ShellOpening> openings = {}, double thickness = 0.3)
{
    Shell shell;
    shell.id = "sh1";
    shell.type = type;
    shell.outline = circleOutline(10.0, 10.0, radius);
    shell.rise = rise;
    shell.thickness = thickness;
    shell.openings = std::move(openings);
    return shell;
}

// The codes of the problems.
std::vector<std::string> codesOf(const std::vector<BuildProblem>& problems)
{
    std::vector<std::string> out;
    for (const BuildProblem& p : problems) out.push_back(p.code);
    return out;
}

// The project of the build fixtures with a shell on its floor.
Project shellProject(const Shell& shell)
{
    Project project = buildProject();
    project.plan.floors[0].shells.push_back(shell);
    return project;
}

// The part of the build plan's first floor with this kind, or null.
const BuildPart* partOfKind(const BuildPlan& plan, const std::string& kind)
{
    for (const BuildPart& part : plan.floorParts.at(0)) {
        if (part.kind == kind) return &part;
    }
    return nullptr;
}

}

TEST_CASE("the three shell types are registered in order", "[shells]")
{
    std::vector<std::string> ids;
    for (const ShellType* type : allShellTypes()) ids.emplace_back(type->id());
    REQUIRE(ids.size() >= 3);
    CHECK(ids[0] == "dome");
    CHECK(ids[1] == "cone");
    CHECK(ids[2] == "geodesic");
    CHECK(shellTypeList().rfind("dome, cone, geodesic", 0) == 0);
    CHECK(findShellType("vault") == nullptr);
}

TEST_CASE("every shell type is 1 at the middle and 0 at the foot and never rises outward", "[shells]")
{
    for (const ShellType* type : allShellTypes()) {
        INFO(std::string(type->id()));
        CHECK(type->profile(0.0) == Approx(1.0));
        CHECK(type->profile(1.0) == Approx(0.0).margin(1e-12));
        double last = 2.0;
        for (int i = 0; i <= 20; ++i) {
            const double h = type->profile(i / 20.0);
            CHECK(h <= last + 1e-12);
            last = h;
        }
    }
    CHECK(findShellType("cone")->profile(0.25) == Approx(0.75));
    CHECK(findShellType("dome")->profile(0.6) == Approx(0.8));
}

TEST_CASE("a round shell with a door and a window has no problem", "[shells]")
{
    const Shell shell = shellOf("dome", 3.0, 3.0,
                                {openingOf("so1", OpeningType::Door, 90.0, 1.0, 2.1), openingOf("so2", OpeningType::Window, 200.0, 0.8, 1.0, 1.0)});
    const ShellCheck check = checkShellBuild(shell, "f1");
    CHECK(check.usable);
    CHECK(check.problems.empty());
    CHECK(check.leftOut.empty());
}

TEST_CASE("an unknown shell type is an error and the shell is not built", "[shells]")
{
    const ShellCheck check = checkShellBuild(shellOf("hyperbolic", 3.0, 3.0), "f1");
    CHECK_FALSE(check.usable);
    REQUIRE(check.problems.size() == 1);
    CHECK(check.problems[0].code == "shell_type_unknown");
    CHECK(check.problems[0].severity == BuildSeverity::Error);
    CHECK(check.problems[0].object == "sh1");
    CHECK(check.problems[0].message.find("dome, cone, geodesic") != std::string::npos);
}

TEST_CASE("an outline that does not go round its middle is an error", "[shells]")
{
    Shell shell = shellOf("dome", 3.0, 3.0);
    shell.outline = {{0, 0}, {10, 0}, {10, 1}, {1, 1}, {1, 9}, {10, 9}, {10, 10}, {0, 10}};
    const ShellCheck check = checkShellBuild(shell, "f1");
    CHECK_FALSE(check.usable);
    REQUIRE(check.problems.size() == 1);
    CHECK(check.problems[0].code == "shell_outline_not_round");
}

TEST_CASE("an oval and a square outline are round", "[shells]")
{
    Shell oval = shellOf("dome", 3.0, 3.0);
    for (PlanXY& p : oval.outline) p.y = 10.0 + (p.y - 10.0) * 0.6;
    CHECK(checkShellBuild(oval, "f1").usable);
    Shell square = shellOf("cone", 3.0, 3.0);
    square.outline = {{0, 0}, {6, 0}, {6, 6}, {0, 6}};
    CHECK(checkShellBuild(square, "f1").usable);
}

TEST_CASE("a shell that is too thick is an error with the limit in the message", "[shells]")
{
    const ShellCheck check = checkShellBuild(shellOf("dome", 3.0, 3.0, {}, 1.6), "f1");
    CHECK_FALSE(check.usable);
    REQUIRE(check.problems.size() == 1);
    CHECK(check.problems[0].code == "shell_too_thick");
    CHECK(check.problems[0].message.find("thinner than 1.5 m") != std::string::npos);
    CHECK(checkShellBuild(shellOf("dome", 3.0, 3.0, {}, 1.4), "f1").usable);
}

TEST_CASE("an opening that reaches above the surface is left out with a warning", "[shells]")
{
    const Shell dome = shellOf("dome", 3.0, 3.0, {openingOf("so1", OpeningType::Door, 0.0, 1.0, 2.8), openingOf("so2", OpeningType::Door, 180.0, 1.0, 2.1)});
    const ShellCheck check = checkShellBuild(dome, "f1");
    CHECK(check.usable);
    CHECK(check.leftOut == std::set<Id>{"so1"});
    REQUIRE(check.problems.size() == 1);
    CHECK(check.problems[0].code == "shell_opening_too_high");
    CHECK(check.problems[0].severity == BuildSeverity::Warning);
    CHECK(check.problems[0].object == "so1");

    const Shell cone = shellOf("cone", 3.0, 3.0, {openingOf("so1", OpeningType::Door, 0.0, 1.0, 2.1), openingOf("so2", OpeningType::Door, 180.0, 1.0, 2.4)});
    const ShellCheck coneCheck = checkShellBuild(cone, "f1");
    CHECK(coneCheck.leftOut == std::set<Id>{"so2"});
}

TEST_CASE("a window sill counts toward the height an opening needs", "[shells]")
{
    const Shell shell = shellOf("dome", 3.0, 3.0, {openingOf("so1", OpeningType::Window, 0.0, 0.8, 1.0, 1.9)});
    const ShellCheck check = checkShellBuild(shell, "f1");
    CHECK(check.leftOut == std::set<Id>{"so1"});
    CHECK(codesOf(check.problems) == std::vector<std::string>{"shell_opening_too_high"});
}

TEST_CASE("an opening as wide as the shell, an unknown shape and a shape that does not fit are left out", "[shells]")
{
    ShellOpening wide = openingOf("so1", OpeningType::Plain, 0.0, 5.6, 1.0);
    ShellOpening banana = openingOf("so2", OpeningType::Door, 90.0, 1.0, 2.0);
    banana.shape = "banana";
    ShellOpening flat = openingOf("so3", OpeningType::Door, 180.0, 1.0, 0.4);
    flat.shape = "round_arch";
    const ShellCheck check = checkShellBuild(shellOf("dome", 3.0, 3.0, {wide, banana, flat}), "f1");
    CHECK(check.leftOut == std::set<Id>{"so1", "so2", "so3"});
    CHECK(codesOf(check.problems) == std::vector<std::string>{"shell_opening_too_wide", "shell_opening_shape", "shell_opening_shape"});
}

TEST_CASE("an opening that overlaps an earlier one is left out and one beside it is kept", "[shells]")
{
    const Shell shell = shellOf("dome", 3.0, 3.0,
                                {openingOf("so1", OpeningType::Door, 0.0, 1.0, 2.0), openingOf("so2", OpeningType::Door, 10.0, 1.0, 2.0),
                                 openingOf("so3", OpeningType::Door, 40.0, 1.0, 2.0), openingOf("so4", OpeningType::Window, 100.0, 0.6, 0.6, 1.2)});
    const ShellCheck check = checkShellBuild(shell, "f1");
    CHECK(check.leftOut == std::set<Id>{"so2"});
    CHECK(codesOf(check.problems) == std::vector<std::string>{"shell_openings_overlap"});
}

TEST_CASE("shellBuild turns the shell into world coordinates", "[shells]")
{
    const Shell shell = shellOf("geodesic", 3.0, 3.0, {openingOf("so1", OpeningType::Door, 90.0, 1.0, 2.1), openingOf("so2", OpeningType::Window, 200.0, 40.0, 40.0)});
    ShellCheck check = checkShellBuild(shell, "f1");
    check.leftOut.insert("so2");
    const std::optional<PartShell> built = shellBuild(shell, check, 0.5);
    REQUIRE(built);
    CHECK(built->type == "geodesic");
    CHECK(built->base == Approx(0.5));
    CHECK(built->rise == Approx(3.0));
    CHECK(built->centre.x == Approx(10.0));
    CHECK(built->centre.y == Approx(-10.0));
    double area = 0.0;
    for (std::size_t i = 0; i < built->outline.size(); ++i) {
        const Vec2& a = built->outline[i];
        const Vec2& b = built->outline[(i + 1) % built->outline.size()];
        area += a.x * b.y - b.x * a.y;
    }
    CHECK(area > 0.0);
    REQUIRE(built->openings.size() == 1);
    const PartShellOpening& o = built->openings[0];
    CHECK(o.id == "so1");
    CHECK(o.kind == "door");
    CHECK(o.direction.x == Approx(0.0).margin(1e-9));
    CHECK(o.direction.y == Approx(-1.0));
    CHECK(o.outline.size() == 4);

    ShellCheck bad;
    bad.usable = false;
    CHECK_FALSE(shellBuild(shell, bad, 0.0));
}

TEST_CASE("shellRadius and shellCentre read a square", "[shells]")
{
    const std::vector<Vec2> square = {{0, 0}, {4, 0}, {4, 4}, {0, 4}};
    const Vec2 c = shellCentre(square);
    CHECK(c.x == Approx(2.0));
    CHECK(c.y == Approx(2.0));
    CHECK(shellRadius(square, c, 0.0) == Approx(2.0));
    CHECK(shellRadius(square, c, std::numbers::pi / 4.0) == Approx(2.0 * std::sqrt(2.0)));
    CHECK(shellOutlineIsRound(square, c));
}

TEST_CASE("a shell goes through the build into the job with its floor", "[shells][parts][schema]")
{
    plynth::test::TempDir tmp("shell-job");
    const Project project = shellProject(shellOf("dome", 3.0, 3.0,
                                                 {openingOf("so1", OpeningType::Door, 90.0, 1.0, 2.1), openingOf("so2", OpeningType::Window, 200.0, 0.8, 1.0, 1.0)}));
    const BuildPlan plan = makeBuildPlan(project, sampleAssetSource(), sampleMaterialSource());
    const BuildPart* shell = partOfKind(plan, "shell");
    const BuildPart* floor = partOfKind(plan, "shell_floor");
    REQUIRE(shell != nullptr);
    REQUIRE(floor != nullptr);
    CHECK(shell->object == "f1_sh1_Shell");
    CHECK(floor->object == "f1_sh1_ShellFloor");
    REQUIRE(shell->shell);
    CHECK_FALSE(shell->shell->slotSet.outer.empty());
    CHECK_FALSE(shell->shell->slotSet.inner.empty());
    CHECK_FALSE(shell->shell->slotSet.edge.empty());
    CHECK_FALSE(shell->shell->slotSet.frame.empty());
    CHECK_FALSE(shell->shell->slotSet.glass.empty());
    CHECK(shell->shell->slotSet.outer != shell->shell->slotSet.inner);
    REQUIRE(floor->prisms.size() == 1);
    CHECK(floor->prisms[0].top - floor->prisms[0].bottom == Approx(kShellFloorThickness));
    CHECK_FALSE(floor->collision.empty());
    for (const BuildProblem& p : plan.problems) CHECK(p.code.rfind("shell_", 0) != 0);

    const Json job = makeBuildJob(project, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    const Json& parts = job["params"]["floors"][0]["parts"];
    bool found = false;
    for (const Json& part : parts) {
        if (part["plynth_kind"] != "shell") continue;
        found = true;
        CHECK(part["shell"]["type"] == "dome");
        CHECK(part["shell"]["openings"].size() == 2);
        CHECK(part["shell"]["slots"].contains("glass"));
        CHECK(part["prisms"].empty());
    }
    CHECK(found);
    const std::string problem = schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("a shell with a door only has no glass slot", "[shells][parts]")
{
    const Project project = shellProject(shellOf("cone", 3.0, 3.0, {openingOf("so1", OpeningType::Door, 90.0, 1.0, 2.1)}));
    const BuildPlan plan = makeBuildPlan(project, sampleAssetSource(), sampleMaterialSource());
    const BuildPart* shell = partOfKind(plan, "shell");
    REQUIRE(shell != nullptr);
    CHECK_FALSE(shell->shell->slotSet.frame.empty());
    CHECK(shell->shell->slotSet.glass.empty());
    const Json written = buildPartToJson(*shell);
    CHECK_FALSE(written["shell"]["slots"].contains("glass"));
}

TEST_CASE("a shell with no opening has neither frame nor glass slot", "[shells][parts]")
{
    const Project project = shellProject(shellOf("geodesic", 3.0, 3.0));
    const BuildPlan plan = makeBuildPlan(project, sampleAssetSource(), sampleMaterialSource());
    const BuildPart* shell = partOfKind(plan, "shell");
    REQUIRE(shell != nullptr);
    CHECK(shell->shell->slotSet.frame.empty());
    CHECK(shell->shell->slotSet.glass.empty());
}

TEST_CASE("a shell of an unknown type shows its error in the build plan and makes no part", "[shells][parts]")
{
    const Project project = shellProject(shellOf("hyperbolic", 3.0, 3.0));
    const BuildPlan plan = makeBuildPlan(project, sampleAssetSource(), sampleMaterialSource());
    CHECK(partOfKind(plan, "shell") == nullptr);
    CHECK(partOfKind(plan, "shell_floor") == nullptr);
    const auto found = std::count_if(plan.problems.begin(), plan.problems.end(), [](const BuildProblem& p) { return p.code == "shell_type_unknown"; });
    CHECK(found == 1);
}

TEST_CASE("a plan without shells makes no shell part", "[shells][parts]")
{
    const BuildPlan plan = makeBuildPlan(buildProject(), sampleAssetSource(), sampleMaterialSource());
    CHECK(partOfKind(plan, "shell") == nullptr);
    CHECK(partOfKind(plan, "shell_floor") == nullptr);
    for (const PartMaker* maker : allPartMakers()) {
        if (maker->id() == "shells" || maker->id() == "shell_floors") CHECK_FALSE(maker->listedFor(buildProject()));
    }
}

TEST_CASE("the shell makers are listed only for a plan that has shells, shells in structure and floors in surfaces", "[shells][parts]")
{
    const PartMaker* shells = nullptr;
    const PartMaker* floors = nullptr;
    for (const PartMaker* maker : allPartMakers()) {
        if (maker->id() == "shells") shells = maker;
        if (maker->id() == "shell_floors") floors = maker;
    }
    REQUIRE(shells != nullptr);
    REQUIRE(floors != nullptr);
    CHECK(shells->exportGroup() == "structure");
    CHECK(floors->exportGroup() == "surfaces");
    CHECK(shells->kinds() == std::vector<std::string>{"shell"});
    CHECK(floors->kinds() == std::vector<std::string>{"shell_floor"});
    CHECK(shells->listedFor(shellProject(shellOf("dome", 3.0, 3.0))));
}

TEST_CASE("a plan with only a shell can be built", "[shells]")
{
    Project project = makeNewProject();
    CHECK_FALSE(checkBuildable(project.plan).ok());
    project.plan.floors[0].shells.push_back(shellOf("dome", 3.0, 3.0));
    CHECK(checkBuildable(project.plan).ok());
}

TEST_CASE("a problem about a shell or one of its openings is placed at the shell's middle", "[shells]")
{
    const Project project = shellProject(shellOf("dome", 3.0, 3.0, {openingOf("so1", OpeningType::Door, 0.0, 1.0, 2.8)}));
    for (const Id& id : {Id("sh1"), Id("so1")}) {
        BuildProblem problem;
        problem.code = "shell_opening_too_high";
        problem.object = id;
        const std::optional<Vec2> at = problemPosition(project.plan, problem);
        REQUIRE(at);
        CHECK(at->x == Approx(10.0));
        CHECK(at->y == Approx(10.0));
    }
}

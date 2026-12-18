#include "../BuildFixtures.h"
#include "../TestSupport.h"

#include <plynth/core/Build.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/native/NativeBuild.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <set>
#include <string>

using namespace plynth;
using Catch::Approx;
namespace fs = std::filesystem;

namespace {

// The sample house, loaded.
Project houseProject()
{
    const ProjectLoad load = loadProject(fs::path(PLYNTH_SAMPLES_DIR) / "projects" / "house");
    plynth::test::requireOk(load.status);
    return load.project;
}

// The object names the Blender build makes for the shell of a plan, from the same build plan: walls, slabs, room floors and
// ceilings, stairs, roofs, parts, trim, railings and guards.
std::set<std::string> expectedObjects(const BuildPlan& plan)
{
    std::set<std::string> names;
    for (std::size_t f = 0; f < plan.floors.size(); ++f) {
        const FloorBuild& floor = plan.floors[f];
        if (!floor.wallSolids.empty()) names.insert(floor.id + "_Walls");
        if (!floor.slab.polygons.empty() || !floor.slab.undersides.empty() || !floor.slab.tops.empty()) names.insert(floor.id + "_Slab");
        for (const RoomBuild& room : floor.rooms) {
            if (!room.polygons.empty()) names.insert(floor.id + "_" + room.id + "_Floor");
            if (!room.ceilingPolygons.empty()) names.insert(floor.id + "_" + room.id + "_Ceiling");
        }
        for (const StairBuild& stair : floor.stairs) {
            if (!stair.asset) names.insert(floor.id + "_" + stair.id + "_Stair");
        }
        for (const RoofBuild& roof : floor.roofs) {
            names.insert(floor.id + "_Roof_" + (roof.index < 10 ? "0" : "") + std::to_string(roof.index));
        }
        if (f < plan.floorParts.size()) {
            for (const BuildPart& part : plan.floorParts[f]) {
                names.insert(part.object);
            }
        }
        if (f < plan.finish.size()) {
            for (const TrimBuild& trim : plan.finish[f].trim) {
                if (!trim.sweeps.empty()) names.insert(trimObjectName(plan.finish[f].floor, trim.kind));
            }
            for (const StairRailing& railing : plan.finish[f].railings) {
                if (!railing.sweeps.empty()) names.insert(railingObjectName(railing));
            }
        }
    }
    for (const BuildPart& part : plan.siteParts) {
        names.insert(part.object);
    }
    return names;
}

// Takes out the objects the openings step makes (doors, windows, their leaves and sashes, thresholds): they come from
// the openings of the plan, not from its parts.
std::set<std::string> withoutOpeningObjects(std::set<std::string> made)
{
    const auto ends = [](const std::string& text, const std::string& tail) {
        return text.size() > tail.size() && text.compare(text.size() - tail.size(), tail.size(), tail) == 0;
    };
    for (auto it = made.begin(); it != made.end();) {
        const std::string& name = *it;
        if (ends(name, "_Leaf") || ends(name, "_Sash") || ends(name, "_Thresholds") || ends(name, "_Door") ||
            ends(name, "_Window")) {
            it = made.erase(it);
        } else {
            ++it;
        }
    }
    return made;
}

}

TEST_CASE("the shell steps are registered in the order of the plan", "[core][native][shell]") {
    std::vector<std::string> ids;
    for (const NativeStep* step : nativeSteps(NativePhase::Build)) {
        if (step->phase() == NativePhase::Build) ids.push_back(std::string(step->id()));
    }
    const auto at = [&](const char* id) {
        const auto it = std::find(ids.begin(), ids.end(), id);
        REQUIRE(it != ids.end());
        return it - ids.begin();
    };
    CHECK(at("walls") < at("slabs"));
    CHECK(at("slabs") < at("rooms"));
    CHECK(at("rooms") < at("stairs"));
    CHECK(at("stairs") < at("roofs"));
    CHECK(at("roofs") < at("parts"));
    CHECK(at("parts") < at("items"));
    CHECK(at("items") < at("assemble"));
    CHECK(ids.back() == "assemble");
}

TEST_CASE("a step id that is taken or badly formed is refused", "[core][native][shell]") {
    class Dummy final : public NativeStep {
    public:
        explicit Dummy(std::string id) : id_(std::move(id)) {}
        std::string_view id() const override { return id_; }
        NativePhase phase() const override { return NativePhase::Build; }
        int order() const override { return 5000; }
        Status run(NativeBuildContext&) const override { return {}; }

    private:
        std::string id_;
    };
    CHECK_FALSE(registerNativeStep(std::make_unique<Dummy>("walls")));
    CHECK_FALSE(registerNativeStep(std::make_unique<Dummy>("Bad Name")));
    CHECK_FALSE(registerNativeStep(std::make_unique<Dummy>("")));
}

TEST_CASE("the native build of the test house gives every shell object the Blender build gives", "[core][native][shell]") {
    const Project project = plynth::test::buildProject();
    const BuildPlan plan = makeBuildPlan(project, {});
    NativeBuildInput input;
    input.project = &project;
    input.plan = &plan;
    const NativeBuildOutcome outcome = buildNativeScene(input);
    plynth::test::requireOk(outcome.status);

    std::set<std::string> made;
    for (const NativeInstance& instance : outcome.scene.instances) made.insert(instance.object);
    for (const BuildProblem& problem : outcome.problems) INFO(problem.code << ": " << problem.message);
    CHECK(withoutOpeningObjects(made) == withoutOpeningObjects(expectedObjects(plan)));
    CHECK(outcome.triangles > 0);
    CHECK(outcome.counts.wallSolids == static_cast<int>(plan.floors[0].wallSolids.size()));
    CHECK(outcome.counts.rooms == static_cast<int>(plan.floors[0].rooms.size()));
    CHECK(outcome.scene.floors.size() == plan.floors.size());
    CHECK(outcome.scene.tags.front() == "Plynth.Building");

    for (const NativeInstance& instance : outcome.scene.instances) {
        INFO(instance.object);
        REQUIRE(instance.mesh < outcome.scene.meshes.size());
        const NativeMesh& mesh = outcome.scene.meshes[instance.mesh];
        CHECK(mesh.hash.size() == 40);
        CHECK(mesh.normals.size() == mesh.positions.size());
        REQUIRE(mesh.uvs.size() == 1);
        CHECK(mesh.uvs[0].size() == mesh.positions.size());
        for (const NativeSubmesh& s : mesh.submeshes) {
            CHECK(std::any_of(outcome.scene.materials.begin(), outcome.scene.materials.end(),
                              [&](const NativeMaterial& m) { return m.slot == s.slot; }));
        }
        for (const Float2& uv : mesh.uvs[0]) {
            CHECK_FALSE(std::isnan(uv.x));
            CHECK_FALSE(std::isnan(uv.y));
        }
    }
    CHECK(outcome.counts.materials == static_cast<int>(outcome.scene.materials.size()));
    std::vector<std::string> stepIds;
    for (const BuildStepTime& s : outcome.steps) stepIds.push_back(s.step);
    CHECK(std::find(stepIds.begin(), stepIds.end(), "walls") != stepIds.end());
    CHECK(std::find(stepIds.begin(), stepIds.end(), "assemble") != stepIds.end());
}

TEST_CASE("the walls of the test house stand between the floor and the wall top and keep each room's floor flat", "[core][native][shell]") {
    const Project project = plynth::test::buildProject();
    const BuildPlan plan = makeBuildPlan(project, {});
    NativeBuildInput input;
    input.project = &project;
    input.plan = &plan;
    const NativeBuildOutcome outcome = buildNativeScene(input);
    const FloorBuild& floor = plan.floors[0];
    for (const NativeInstance& instance : outcome.scene.instances) {
        const NativeMesh& mesh = outcome.scene.meshes[instance.mesh];
        const double dz = instance.transform[14];
        if (instance.kind == "walls") {
            double low = 1e9, high = -1e9;
            for (const Float3& p : mesh.positions) {
                low = std::min<double>(low, p.z + dz);
                high = std::max<double>(high, p.z + dz);
            }
            CHECK(low == Approx(floor.elevation).margin(1e-4));
            CHECK(high == Approx(floor.elevation + floor.wallSolids.front().height).margin(1e-4));
        }
        if (instance.kind == "floor") {
            for (const Float3& p : mesh.positions) CHECK(p.z + dz == Approx(floor.rooms.front().floorZ).margin(1e-4));
        }
    }
}

TEST_CASE("the native build of the sample house makes every kind of shell object", "[core][native][shell]") {
    const Project project = houseProject();
    const BuildPlan plan = makeBuildPlan(project, {});
    NativeBuildInput input;
    input.project = &project;
    input.plan = &plan;
    const NativeBuildOutcome outcome = buildNativeScene(input);
    plynth::test::requireOk(outcome.status);
    std::set<std::string> made;
    for (const NativeInstance& instance : outcome.scene.instances) made.insert(instance.object);
    for (const BuildProblem& problem : outcome.problems) INFO(problem.code << ": " << problem.message);
    CHECK(withoutOpeningObjects(made) == withoutOpeningObjects(expectedObjects(plan)));
    std::set<std::string> kinds;
    for (const NativeInstance& instance : outcome.scene.instances) kinds.insert(instance.kind);
    CHECK(kinds.count("walls") == 1);
    CHECK(kinds.count("floor") == 1);
    CHECK(kinds.count("ceiling") == 1);
    for (const BuildProblem& p : outcome.problems) {
        INFO(p.code << ": " << p.message);
        CHECK(p.code != "slab_failed");
        CHECK(p.code != "stair_failed");
        CHECK(p.code != "roof_failed");
    }
}

TEST_CASE("equal builds give equal scenes", "[core][native][shell]") {
    const Project project = plynth::test::buildProject();
    const BuildPlan plan = makeBuildPlan(project, {});
    NativeBuildInput input;
    input.project = &project;
    input.plan = &plan;
    const NativeBuildOutcome a = buildNativeScene(input);
    const NativeBuildOutcome b = buildNativeScene(input);
    CHECK(a.scene == b.scene);
}

TEST_CASE("a build that is asked to stop is cancelled", "[core][native][shell]") {
    const Project project = plynth::test::buildProject();
    const BuildPlan plan = makeBuildPlan(project, {});
    NativeBuildInput input;
    input.project = &project;
    input.plan = &plan;
    std::stop_source source;
    source.request_stop();
    const NativeBuildOutcome outcome = buildNativeScene(input, source.get_token());
    CHECK(outcome.status.code == ErrorCode::Cancelled);
}

TEST_CASE("the build with the native engine needs no Blender, writes building.glb and says so in its report", "[core][native][shell][build]") {
    plynth::test::TempDir tmp("native-build");
    const fs::path folder = tmp.path() / "house";
    fs::copy(fs::path(PLYNTH_SAMPLES_DIR) / "projects" / "house", folder, fs::copy_options::recursive);
    const ProjectLoad load = loadProject(folder);
    plynth::test::requireOk(load.status);

    BuildRequest request;
    request.projectFolder = folder;
    request.project = load.project;
    request.engine = BuildEngine::Native;
    const BuildReport report = runBuild(request);
    plynth::test::requireOk(report.status);
    CHECK(report.engine == BuildEngine::Native);
    CHECK(report.blendFile.empty());
    CHECK(report.fbxFile.empty());
    CHECK(report.glbFile == buildFolder(folder) / "building.glb");
    CHECK(fs::exists(report.glbFile));
    CHECK(report.triangles > 0);
    REQUIRE(report.steps.size() > 2);
    CHECK(report.steps.front().step == "check");
    CHECK(report.steps.back().step == "write_glb");

    const BuildReportRead read = readBuildReport(folder);
    plynth::test::requireOk(read.status);
    CHECK(read.report.engine == BuildEngine::Native);
    CHECK(read.report.glbFile == report.glbFile);
    const Json json = buildReportToJson(report);
    CHECK(json.at("engine") == "native");
    CHECK(json.at("outputs").at("glb_file").is_string());
}

TEST_CASE("a Blender build report says nothing of the engine or the GLB file", "[core][native][shell][build]") {
    BuildReport report;
    report.startedAt = sessionNow();
    const Json json = buildReportToJson(report);
    CHECK_FALSE(json.contains("engine"));
    CHECK_FALSE(json.at("outputs").contains("glb_file"));
}

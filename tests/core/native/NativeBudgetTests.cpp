#include "NativeTestScene.h"

#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/Project.h>
#include <plynth/core/native/NativeExport.h>

#include <catch2/catch_test_macros.hpp>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

TEST_CASE("a native export measures its budget, its performance and its weight", "[core][native][export][budget][nx339]") {
    TempDir dir("nbudget");
    Project project = makeNewProject();
    project.settings.name = "Sample";
    NativeScene scene = sampleScene(dir.path());
    scene.instances[2].library.reset();
    fs::create_directories(buildFolder(dir.path()));
    requireOk(writeGlb(scene, buildFolder(dir.path()) / std::string(kBuildGlbFileName)));
    ExportRequest r;
    r.projectFolder = dir.path();
    r.project = project;
    r.settings.force = true;
    const ExportReport report = runExport(r);
    requireOk(report.status);

    const ExportBudgetReport& b = report.budget;
    CHECK(b.materials == 2);
    CHECK(b.materialNames == std::vector<std::string>{"brick_red", "white_trim"});
    CHECK(b.drawnTriangles == sceneTriangles(scene));
    CHECK(b.uniqueTriangles == meshTriangles(scene.meshes[0]) + meshTriangles(scene.meshes[1]));
    CHECK(b.instanceMeshes == 1);
    CHECK(b.placements == 2);
    CHECK(b.slotCount == 4);
    REQUIRE(b.textures.size() == 1);
    CHECK(b.textures[0].file == "wall.png");
    CHECK(b.textureBytes > 0);
    REQUIRE(b.performance.measured);
    CHECK(b.performance.building.meshes == 3);
    CHECK(b.performance.building.drawCalls == 6);
    CHECK(b.performance.building.textures == 1);
    CHECK(b.performance.building.textureMemory == textureMemoryBytes(16));
    REQUIRE(b.performance.floors.size() == 1);
    CHECK(b.performance.floors[0].counts.meshes == 3);

    REQUIRE(report.weight.has_value());
    CHECK(report.weight->before.meshes == 3);
    CHECK(report.weight->after.meshes == 2);
    CHECK(report.weight->cuts.sharedMeshes == 1);
    CHECK(report.weight->after.storedTriangles < report.weight->before.storedTriangles);
    CHECK(report.weight->fileBytes > 0);

    const bool hasBudgetCheck = std::any_of(report.checks.begin(), report.checks.end(), [](const QualityCheckResult& c) { return c.id == "budget"; });
    CHECK(hasBudgetCheck);
    const ExportReportRead again = readExportReport(dir.path());
    requireOk(again.status);
    CHECK(again.report.weight.has_value());
    CHECK(again.report.budget.materials == 2);
}

TEST_CASE("a project budget that the building passes is reported as a warning, not a block", "[core][native][export][budget][nx339]") {
    TempDir dir("nbudget-over");
    Project project = makeNewProject();
    project.settings.name = "Sample";
    project.settings.budget.buildingTriangles = 1000;
    project.settings.budget.materials = 1;
    NativeScene scene = sampleScene(dir.path());
    scene.instances[2].library.reset();
    fs::create_directories(buildFolder(dir.path()));
    requireOk(writeGlb(scene, buildFolder(dir.path()) / std::string(kBuildGlbFileName)));
    ExportRequest r;
    r.projectFolder = dir.path();
    r.project = project;
    r.settings.force = true; // the scene was written by hand, so there is no build report
    const ExportReport report = runExport(r);
    requireOk(report.status);
    CHECK(report.overridden == std::vector<std::string>{"build_current"});
    for (const QualityCheckResult& c : report.checks) {
        if (c.id != "budget") continue;
        CHECK(c.status == QualityStatus::Warning);
        CHECK_FALSE(c.findings.empty());
    }
}

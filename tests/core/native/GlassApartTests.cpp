#include "NativeTestScene.h"

#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/Project.h>
#include <plynth/core/native/NativeExport.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <fstream>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

TEST_CASE("a link export cuts the glass of a building mesh into a mesh of its own", "[core][native][export]") {
    TempDir dir("glass-apart");
    Project project = makeNewProject();
    project.settings.name = "Sample";
    NativeScene scene = sampleScene(dir.path());
    scene.instances[2].library.reset();
    scene.instances[2].opening.reset();
    scene.instances[2].group = "shell";
    scene.materials[1].alpha = NativeAlpha::Blend; // the "trim" slot is glass
    fs::create_directories(buildFolder(dir.path()));
    requireOk(writeGlb(scene, buildFolder(dir.path()) / std::string(kBuildGlbFileName)));
    ExportRequest r;
    r.projectFolder = dir.path();
    r.project = project;
    r.settings.profile = ExportProfile::Unreal;
    r.settings.force = true;
    r.outputFolder = buildFolder(dir.path()) / "links" / "unreal" / "out";
    const ExportReport report = runExport(r);
    requireOk(report.status);
    std::ifstream in(report.linkBundleFile, std::ios::binary);
    const nlohmann::json bundle = nlohmann::json::parse(in);
    int glass = 0;
    int solid = 0;
    for (const nlohmann::json& mesh : bundle.at("meshes")) {
        const std::string asset = mesh.at("asset");
        if (asset.find("_Far") != std::string::npos) continue; // the far version has its own rules
        if (asset.size() > 6 && asset.compare(asset.size() - 6, 6, "_Glass") == 0) {
            ++glass;
            CHECK(mesh.at("translucent").get<bool>());
            CHECK(mesh.at("slots") == nlohmann::json::array({"trim"}));
        } else if (asset.rfind("SM_", 0) == 0) {
            ++solid;
            CHECK_FALSE(mesh.at("translucent").get<bool>());
            CHECK(mesh.at("slots") == nlohmann::json::array({"wall"}));
        }
    }
    // The glass of both meshes is then one mesh for the whole building.
    CHECK(glass == 1);
    CHECK(solid == 2);
}

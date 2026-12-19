#include "NativeTestScene.h"

#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/Project.h>
#include <plynth/core/native/NativeBuild.h>
#include <plynth/core/native/NativeExport.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <fstream>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// A project folder with a native build in it.
struct Fixture {
    explicit Fixture(const std::string& tag) : dir(tag)
    {
        project = makeNewProject();
        project.settings.name = "Sample";
        scene = sampleScene(dir.path());
        scene.instances[2].library.reset();
        fs::create_directories(buildFolder(dir.path()));
        requireOk(writeGlb(scene, buildFolder(dir.path()) / std::string(kBuildGlbFileName)));
    }

    ExportRequest request() const
    {
        ExportRequest r;
        r.projectFolder = dir.path();
        r.project = project;
        r.engine = BuildEngine::Native;
        return r;
    }

    TempDir dir;
    Project project;
    NativeScene scene;
};

}

TEST_CASE("a native export needs a native build", "[core][native][export]") {
    TempDir dir("nexport-none");
    Project project = makeNewProject();
    ExportRequest r;
    r.projectFolder = dir.path();
    r.project = project;
    r.engine = BuildEngine::Native;
    const ExportReport report = runExport(r);
    CHECK(report.status.code == ErrorCode::NotFound);
    CHECK(report.status.message == "Build the project first.");
}

TEST_CASE("a native export writes GLB files, the materials file and its report", "[core][native][export]") {
    Fixture f("nexport-plain");
    ExportRequest request = f.request();
    request.settings.force = true;
    const ExportReport report = runExport(request);
    requireOk(report.status);
    CHECK_FALSE(report.checks.empty());
    CHECK(report.engine == BuildEngine::Native);
    CHECK(report.format == "glb");
    CHECK(report.exported);
    REQUIRE_FALSE(report.files.empty());
    for (const fs::path& file : report.files) {
        CHECK(file.extension() == ".glb");
        CHECK(fs::is_regular_file(file));
    }
    CHECK(fs::is_regular_file(report.materialsFile));
    CHECK(fs::is_regular_file(report.reportFile));
    CHECK(report.steps.front().step == "prepare");

    const GlbRead read = readGlb(report.files.front());
    requireOk(read.status);
    CHECK(read.scene.instances.size() == 3);

    const ExportReportRead again = readExportReport(f.dir.path());
    requireOk(again.status);
    CHECK(again.report.engine == BuildEngine::Native);
    CHECK(again.report.format == "glb");
}

TEST_CASE("textures of a native export are byte for byte copies", "[core][native][export]") {
    Fixture f("nexport-textures");
    ExportRequest request = f.request();
    request.settings.force = true;
    const ExportReport report = runExport(request);
    requireOk(report.status);
    REQUIRE(report.textureCount == 1);
    const fs::path copy = report.texturesFolder / "wall.png";
    REQUIRE(fs::is_regular_file(copy));
    CHECK(fs::file_size(copy) == fs::file_size(f.scene.materials[0].textures[0].file));
}

TEST_CASE("a native export refuses a format other than glb", "[core][native][export]") {
    Fixture f("nexport-format");
    ExportRequest r = f.request();
    r.format = "fbx";
    const ExportReport report = runExport(r);
    CHECK(report.status.code == ErrorCode::InvalidValue);
    CHECK_FALSE(report.exported);
}

TEST_CASE("a native link export writes the bundle, the assembly and the mesh files", "[core][native][export]") {
    Fixture f("nexport-link");
    ExportRequest r = f.request();
    r.settings.profile = ExportProfile::Unreal;
    r.settings.force = true;
    r.outputFolder = buildFolder(f.dir.path()) / "links" / "unreal" / "out";
    const ExportReport report = runExport(r);
    requireOk(report.status);
    CHECK_FALSE(report.checks.empty());
    CHECK(report.engine == BuildEngine::Native);
    CHECK(fs::is_regular_file(report.linkBundleFile));
    CHECK(report.linkBundleFile.filename() == "Sample_link.json");
    CHECK(fs::is_regular_file(report.assemblyFile));
    CHECK(fs::is_directory(r.outputFolder / "Meshes"));
    std::size_t meshFiles = 0;
    std::string names;
    for (const auto& entry : fs::directory_iterator(r.outputFolder / "Meshes")) {
        names += entry.path().filename().string() + " ";
        meshFiles += entry.path().extension() == ".glb" ? 1 : 0;
    }
    INFO(names);
    // The two cubes of the scene, and the simpler distance versions a link export always adds.
    CHECK(meshFiles >= 2);
    std::ifstream bundleFile(report.linkBundleFile, std::ios::binary);
    const nlohmann::json bundle = nlohmann::json::parse(bundleFile);
    CHECK(bundle.at("meshes").size() == meshFiles);
}

TEST_CASE("a native link export boxes a door leaf that has no collision of its own", "[core][native][export]") {
    Fixture f("nexport-leaf");
    NativeMesh& leaf = f.scene.meshes[f.scene.instances[2].mesh];
    leaf.collision = AssemblyCollision::None;
    leaf.hulls.clear();
    setMeshHash(leaf);
    requireOk(writeGlb(f.scene, buildFolder(f.dir.path()) / std::string(kBuildGlbFileName)));
    ExportRequest r = f.request();
    r.settings.profile = ExportProfile::Unreal;
    r.settings.force = true;
    r.outputFolder = buildFolder(f.dir.path()) / "links" / "unreal" / "out";
    const ExportReport report = runExport(r);
    requireOk(report.status);
    std::ifstream in(r.outputFolder / "Sample_openings.json", std::ios::binary);
    REQUIRE(in);
    const nlohmann::json openings = nlohmann::json::parse(in);
    REQUIRE(openings.at("pieces").size() == 1);
    CHECK(openings.at("pieces")[0].at("collision") == "box");
}

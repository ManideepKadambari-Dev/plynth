#include "FakeBlender.h"
#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/Export.h>
#include <plynth/core/ExportFormat.h>
#include <plynth/core/ExportGroups.h>
#include <plynth/core/ProjectFiles.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <string>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// A built project folder (a stand in building.blend), a fake Blender and a request to export it.
struct FormatFixture {
    explicit FormatFixture(const std::string& tag) : tmp(tag)
    {
        projectFolder = tmp.path() / "Project";
        fs::create_directories(projectFolder / "build");
        std::ofstream(projectFolder / "build" / "building.blend", std::ios::binary) << "FAKEBLEND";
        blenderFolder = tmp.path() / "blender";
        const fs::path exe = makeFakeBlender(blenderFolder, "5.2.0", "");
        request.projectFolder = projectFolder;
        request.reuse = false;
        request.project = squareProjectWithWalls();
        request.project.settings.name = "Square";
        request.blender = inspectBlender(exe);
        request.run.scriptsFolder = makeFakeScripts(tmp.path() / "scripts");
    }

    fs::path exportDir() const { return projectFolder / "export"; }

    // The params of the last job the fake Blender got.
    Json lastJobParams() const
    {
        std::ifstream in(blenderFolder / "fake_jobs.log");
        std::string line, last;
        while (std::getline(in, line)) {
            if (!line.empty()) last = line;
        }
        return Json::parse(last)["params"];
    }

    TempDir tmp;
    fs::path projectFolder;
    fs::path blenderFolder;
    ExportRequest request;
};

}

TEST_CASE("FBX and GLB are registered export formats", "[core][exportformat]")
{
    const ExportFormat* fbx = findExportFormat(kFbxFormatId);
    const ExportFormat* glb = findExportFormat(kGlbFormatId);
    REQUIRE(fbx);
    REQUIRE(glb);
    CHECK(fbx->extension() == ".fbx");
    CHECK(glb->extension() == ".glb");
    CHECK(fbx->canEmbed());
    CHECK_FALSE(fbx->alwaysEmbeds());
    CHECK(glb->alwaysEmbeds());
    CHECK(fbx->readerNotes(false).size() == 3);
    CHECK(fbx->readerNotes(true).front().find("inside") != std::string::npos);
    CHECK(exportFileInFormat("Square_Walls.fbx", *glb) == "Square_Walls.glb");
    CHECK(findExportFormat("obj") == nullptr);
}

TEST_CASE("a GLB export names its files .glb, asks for the textures inside and says so in the report", "[core][exportformat][export]")
{
    FormatFixture f("format-glb");
    f.request.format = std::string(kGlbFormatId);
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    REQUIRE(report.files == std::vector<fs::path>{f.exportDir() / "Square.glb"});
    CHECK(report.format == "glb");
    CHECK(report.embedded);
    CHECK_FALSE(report.formatNotes.empty());
    const Json params = f.lastJobParams();
    CHECK(params["format"] == "glb");
    CHECK(params["embed_textures"] == true);
    CHECK(params["groups"][0]["file"] == "Square.glb");
    CHECK(fs::is_regular_file(f.exportDir() / "Square.glb"));
    CHECK_FALSE(fs::exists(f.exportDir() / "Textures"));

    const nlohmann::json written = nlohmann::json::parse(readTextFile(f.exportDir() / "export_report.json"));
    CHECK(written["file_format"] == "glb");
    CHECK(written["embedded"] == true);
    CHECK(written["format_notes"].size() == report.formatNotes.size());
    CHECK(schemaProblem("export-report.schema.json", written).empty());

    // Back to FBX: the GLB the last report listed goes and the textures are beside the file again.
    f.request.format = std::string(kFbxFormatId);
    const ExportReport again = runExport(f.request);
    requireOk(again.status);
    CHECK(fs::is_regular_file(f.exportDir() / "Square.fbx"));
    CHECK_FALSE(fs::exists(f.exportDir() / "Square.glb"));
    CHECK(fs::is_directory(f.exportDir() / "Textures"));
    CHECK_FALSE(f.lastJobParams().contains("format"));
    CHECK_FALSE(f.lastJobParams().contains("embed_textures"));
}

TEST_CASE("an FBX export with textures inside writes one file and the saved choice is used", "[core][exportformat][export]")
{
    FormatFixture f("format-embed");
    ExportOptions options;
    options.plain.embedTextures = true;
    requireOk(writeExportOptions(f.projectFolder, options));
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    CHECK(report.format == "fbx");
    CHECK(report.embedded);
    CHECK(f.lastJobParams()["embed_textures"] == true);
    CHECK_FALSE(f.lastJobParams().contains("format"));
    CHECK_FALSE(fs::exists(f.exportDir() / "Textures"));

    // The request wins over the saved choice.
    f.request.embedTextures = false;
    const ExportReport beside = runExport(f.request);
    requireOk(beside.status);
    CHECK_FALSE(beside.embedded);
    CHECK(fs::is_directory(f.exportDir() / "Textures"));
}

TEST_CASE("an unknown format is refused before anything is written", "[core][exportformat][export]")
{
    FormatFixture f("format-unknown");
    f.request.format = std::string("obj");
    const ExportReport report = runExport(f.request);
    CHECK(report.status.code == ErrorCode::InvalidValue);
    CHECK(report.status.message.find("fbx") != std::string::npos);
    CHECK_FALSE(fs::exists(f.exportDir()));
}

TEST_CASE("an engine link export stays FBX with the textures beside it", "[core][exportformat][export]")
{
    FormatFixture f("format-unreal");
    ExportOptions options;
    options.plain.format = std::string(kGlbFormatId);
    requireOk(writeExportOptions(f.projectFolder, options));
    f.request.settings.profile = ExportProfile::Unreal;
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    CHECK(report.format == "fbx");
    CHECK_FALSE(report.embedded);
    CHECK_FALSE(f.lastJobParams().contains("format"));
    CHECK_FALSE(f.lastJobParams().contains("lod_groups"));
}

TEST_CASE("the plain export asks for LOD groups unless the saved choice or the request says no", "[core][exportformat][export][lods]")
{
    FormatFixture f("format-lods");
    const ExportReport first = runExport(f.request);
    requireOk(first.status);
    CHECK(f.lastJobParams()["lod_groups"] == true);
    CHECK(first.lodMeshes == 2);
    CHECK(first.lodTriangles == std::vector<long long>{144, 72, 24});
    const nlohmann::json written = nlohmann::json::parse(readTextFile(f.exportDir() / "export_report.json"));
    CHECK(written["lod_triangles"] == nlohmann::json::array({144, 72, 24}));
    CHECK(schemaProblem("export-report.schema.json", written).empty());
    const ExportReportRead read = readExportReport(f.projectFolder);
    requireOk(read.status);
    CHECK(read.report.lodTriangles == first.lodTriangles);

    // The saved choice turns them off, the request turns them on again.
    ExportOptions options;
    options.plain.lods = false;
    requireOk(writeExportOptions(f.projectFolder, options));
    const ExportReport off = runExport(f.request);
    requireOk(off.status);
    CHECK_FALSE(f.lastJobParams().contains("lod_groups"));
    CHECK(off.lodTriangles.empty());
    const nlohmann::json offWritten = nlohmann::json::parse(readTextFile(f.exportDir() / "export_report.json"));
    CHECK_FALSE(offWritten.contains("lod_triangles"));
    f.request.lods = true;
    requireOk(runExport(f.request).status);
    CHECK(f.lastJobParams()["lod_groups"] == true);

    // And the other way round: on in the file, off in the request.
    requireOk(writeExportOptions(f.projectFolder, ExportOptions{}));
    f.request.lods = false;
    requireOk(runExport(f.request).status);
    CHECK_FALSE(f.lastJobParams().contains("lod_groups"));
}

TEST_CASE("a GLB export asks for LOD groups too", "[core][exportformat][export][lods]")
{
    FormatFixture f("format-lods-glb");
    f.request.format = std::string(kGlbFormatId);
    requireOk(runExport(f.request).status);
    CHECK(f.lastJobParams()["lod_groups"] == true);
}

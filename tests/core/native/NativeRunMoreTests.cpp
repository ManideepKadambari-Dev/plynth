#include "../CatalogSupport.h"
#include "../SchemaSupport.h"
#include "../SquareFixtures.h"
#include "../TestSupport.h"
#include "NativeTestScene.h"

#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/ExportAssembly.h>
#include <plynth/core/ExportGroups.h>
#include <plynth/core/ExportMaterials.h>
#include <plynth/core/Process.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/native/NativeBuild.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// The square with room r1, a ceiling light and a door, built natively in a project folder, with a request to export it.
struct Run {
    explicit Run(const std::string& tag) : tmp(tag)
    {
        folder = tmp.path() / "Project";
        fs::create_directories(folder);
        project = squareProjectWithWalls();
        project.settings.name = "Square";
        Room r;
        r.id = "r1";
        r.walls = {"w1", "w2", "w3", "w4"};
        project.plan.floors[0].rooms = {r};
        LightMarker light;
        light.id = "l1";
        light.room = "r1";
        light.x = 2.0;
        light.y = 2.0;
        light.z = 2.9;
        project.plan.floors[0].lights = {light};
        buildRequest.projectFolder = folder;
        buildRequest.project = project;
        request.projectFolder = folder;
        request.project = project;
        request.reuse = false;
        requireOk(runBuild(buildRequest).status);
    }

    fs::path exportDir() const { return folder / "export"; }
    fs::path reportFile() const { return exportDir() / "export_report.json"; }

    std::set<std::string> entries() const
    {
        std::set<std::string> names;
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(exportDir(), ec)) names.insert(entry.path().filename().string());
        return names;
    }

    // Makes the request an Unreal export that asks for the kit or not, as the Unreal link does.
    void askKit(bool on)
    {
        request.settings.profile = ExportProfile::Unreal;
        request.kit = on;
    }

    // Makes the project a grouped one with a second room and an item of the second room's furniture group.
    void makeGrouped()
    {
        request.project.settings.exportMode = ExportMode::Grouped;
        Floor& floor = request.project.plan.floors[0];
        Room r2;
        r2.id = "r2";
        r2.type = "bedroom";
        r2.walls = {"w1", "w2"};
        floor.rooms.push_back(r2);
    }

    TempDir tmp;
    fs::path folder;
    Project project;
    BuildRequest buildRequest;
    ExportRequest request;
};

// A scene written straight into a project folder as the build file. It fails a check unless the export is forced.
struct SceneRun {
    explicit SceneRun(const std::string& tag) : dir(tag)
    {
        project = makeNewProject();
        project.settings.name = "Sample";
        scene = sampleScene(dir.path());
        scene.instances[2].library.reset();
        fs::create_directories(buildFolder(dir.path()));
        requireOk(writeGlb(scene, buildFolder(dir.path()) / std::string(kBuildGlbFileName)));
    }

    ExportRequest request(bool force = false) const
    {
        ExportRequest r;
        r.projectFolder = dir.path();
        r.project = project;
        r.reuse = false;
        r.settings.force = force;
        return r;
    }

    fs::path exportDir() const { return dir.path() / "export"; }

    TempDir dir;
    Project project;
    NativeScene scene;
};

std::string reportProblem(const fs::path& file)
{
    return schemaProblem("export-report.schema.json", nlohmann::json::parse(readTextFile(file)));
}

// A check that fails for the scene the build file holds, for the tests of a blocked export.
std::string firstFailedCheck(const ExportReport& report)
{
    for (const QualityCheckResult& check : report.checks) {
        if (check.status == QualityStatus::Fail) return check.id;
    }
    return {};
}

}

TEST_CASE("a failed check blocks the export and leaves the last one alone", "[core][native][run][export][checks]") {
    SceneRun f("nmore-blocked");
    const ExportReport first = runExport(f.request(true));
    requireOk(first.status);
    REQUIRE(first.files.size() == 1);
    const fs::path glb = first.files[0];
    const std::string failed = firstFailedCheck(first);
    REQUIRE_FALSE(failed.empty());
    writeBytes(glb, "LASTGOOD");

    const ExportReport blocked = runExport(f.request());
    CHECK(blocked.status.code == ErrorCode::QualityFailed);
    CHECK_FALSE(blocked.exported);
    CHECK_FALSE(blocked.passed());
    CHECK(blocked.failCount() >= 1);
    CHECK(blocked.files == std::vector<fs::path>{glb});
    CHECK(readTextFile(glb) == "LASTGOOD");
    CHECK(fs::exists(f.exportDir() / "Textures"));
    CHECK_FALSE(fs::exists(f.exportDir() / ".staging"));
    CHECK_FALSE(fs::exists(buildFolder(f.dir.path()) / "build.lock"));

    INFO(reportProblem(f.exportDir() / "export_report.json"));
    CHECK(reportProblem(f.exportDir() / "export_report.json").empty());
    const nlohmann::json written = nlohmann::json::parse(readTextFile(f.exportDir() / "export_report.json"));
    CHECK(written["ok"] == false);
    CHECK(written["exported"] == false);
    CHECK(written["error"]["code"] == "quality_failed");
    CHECK(written["quality"]["passed"] == false);
    CHECK(written["outputs"]["files"].size() == 1);
}

TEST_CASE("force exports past a failed check and names it", "[core][native][run][export][checks]") {
    SceneRun f("nmore-force");
    const ExportReport report = runExport(f.request(true));
    requireOk(report.status);
    CHECK(report.exported);
    CHECK(report.forced);
    REQUIRE_FALSE(report.overridden.empty());
    std::vector<std::string> failed;
    for (const QualityCheckResult& check : report.checks) {
        if (check.status == QualityStatus::Fail) failed.push_back(check.id);
    }
    CHECK(report.overridden == failed);
    CHECK_FALSE(report.passed());
    CHECK(fs::exists(report.files[0]));

    CHECK(reportProblem(f.exportDir() / "export_report.json").empty());
    const nlohmann::json written = nlohmann::json::parse(readTextFile(f.exportDir() / "export_report.json"));
    CHECK(written["ok"] == true);
    CHECK(written["forced"] == true);
    CHECK(written["overridden"] == nlohmann::json(failed));
}

TEST_CASE("a blocked or check only export keeps the old file list so a rename cleans up later", "[core][native][run][export][checks]") {
    SceneRun f("nmore-rename-blocked");
    ExportRequest request = f.request(true);
    requireOk(runExport(request).status);
    REQUIRE(fs::exists(f.exportDir() / "Sample.glb"));

    f.project.settings.name = "Other";
    CHECK(runExport(f.request()).status.code == ErrorCode::QualityFailed);
    ExportReportRead read = readExportReport(f.dir.path());
    requireOk(read.status);
    CHECK(read.report.files == std::vector<fs::path>{f.exportDir() / "Sample.glb"});

    request = f.request(true);
    request.settings.write = false;
    requireOk(runExport(request).status);
    read = readExportReport(f.dir.path());
    requireOk(read.status);
    CHECK(read.report.files == std::vector<fs::path>{f.exportDir() / "Sample.glb"});

    requireOk(runExport(f.request(true)).status);
    CHECK(fs::exists(f.exportDir() / "Other.glb"));
    CHECK_FALSE(fs::exists(f.exportDir() / "Sample.glb"));
}

TEST_CASE("an export that cannot replace a file in use keeps the whole last export", "[core][native][run][export][atomic]") {
    SceneRun f("nmore-locked-file");
    requireOk(runExport(f.request(true)).status);
    writeBytes(f.exportDir() / "Textures" / "T_Old.png", "OLD");
    const std::string before = readTextFile(f.exportDir() / "Sample.glb");

    // Another program holds the old file open, so it cannot be moved out of the way.
    const HANDLE holder = CreateFileW((f.exportDir() / "Sample.glb").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
    REQUIRE(holder != INVALID_HANDLE_VALUE);
    f.project.settings.name = "Other";
    const ExportReport failed = runExport(f.request(true));
    CHECK(failed.status.code == ErrorCode::CannotWrite);
    CHECK_FALSE(failed.exported);
    CloseHandle(holder);

    CHECK(readTextFile(f.exportDir() / "Sample.glb") == before);
    CHECK(fs::exists(f.exportDir() / "Textures" / "T_Old.png"));
    CHECK(fs::exists(f.exportDir() / "Sample_materials.json"));
    CHECK_FALSE(fs::exists(f.exportDir() / "Other.glb"));
    CHECK_FALSE(fs::exists(f.exportDir() / "Other_materials.json"));
    CHECK_FALSE(fs::exists(f.exportDir() / ".staging"));
    CHECK_FALSE(fs::exists(f.exportDir() / ".staging-old"));

    requireOk(runExport(f.request(true)).status);
    CHECK(fs::exists(f.exportDir() / "Other.glb"));
    CHECK_FALSE(fs::exists(f.exportDir() / "Sample.glb"));
    CHECK_FALSE(fs::exists(f.exportDir() / "Textures" / "T_Old.png"));
    CHECK_FALSE(fs::exists(f.exportDir() / ".staging-old"));
}

TEST_CASE("a plain export writes the materials file and names it in the report", "[core][native][run][export][materials]") {
    SceneRun f("nmore-materials");
    const ExportReport report = runExport(f.request(true));
    requireOk(report.status);
    CHECK(report.materialsFile == f.exportDir() / "Sample_materials.json");
    REQUIRE(fs::is_regular_file(report.materialsFile));
    const nlohmann::json file = nlohmann::json::parse(readTextFile(report.materialsFile));
    INFO(schemaProblem("export-materials.schema.json", file));
    CHECK(schemaProblem("export-materials.schema.json", file).empty());
    CHECK(file["building"] == "Sample");
    CHECK(file["materials"].size() == f.scene.materials.size());
    const ExportReportRead read = readExportReport(f.dir.path());
    requireOk(read.status);
    CHECK(read.report.materialsFile == report.materialsFile);
}

TEST_CASE("a blocked export keeps the last materials file and the report keeps naming it", "[core][native][run][export][materials]") {
    SceneRun f("nmore-materials-blocked");
    requireOk(runExport(f.request(true)).status);
    writeBytes(f.exportDir() / "Sample_materials.json", "{\"mark\": 1}");
    const ExportReport stopped = runExport(f.request());
    CHECK(stopped.status.code == ErrorCode::QualityFailed);
    CHECK_FALSE(stopped.exported);
    CHECK(stopped.materialsFile == f.exportDir() / "Sample_materials.json");
    CHECK(readTextFile(f.exportDir() / "Sample_materials.json") == "{\"mark\": 1}");
}

TEST_CASE("a checks only export writes no materials file", "[core][native][run][export][materials]") {
    SceneRun f("nmore-materials-check");
    ExportRequest request = f.request(true);
    request.settings.write = false;
    const ExportReport report = runExport(request);
    requireOk(report.status);
    CHECK(report.materialsFile.empty());
    CHECK_FALSE(fs::exists(f.exportDir() / "Sample_materials.json"));
}

TEST_CASE("a link export writes the materials file into its own folder", "[core][native][run][export][materials]") {
    SceneRun f("nmore-materials-link");
    ExportRequest request = f.request(true);
    request.settings.profile = ExportProfile::Unreal;
    request.outputFolder = f.dir.path() / "out";
    const ExportReport report = runExport(request);
    requireOk(report.status);
    REQUIRE(report.exported);
    CHECK(report.materialsFile == f.dir.path() / "out" / "Sample_materials.json");
    CHECK_FALSE(fs::exists(f.exportDir() / "Sample_materials.json"));
    const nlohmann::json file = nlohmann::json::parse(readTextFile(report.materialsFile));
    CHECK(schemaProblem("export-materials.schema.json", file).empty());
    CHECK(file["materials"].size() == f.scene.materials.size());
}

TEST_CASE("a rename removes the materials file of the old name", "[core][native][run][export][materials]") {
    SceneRun f("nmore-materials-rename");
    requireOk(runExport(f.request(true)).status);
    REQUIRE(fs::exists(f.exportDir() / "Sample_materials.json"));
    f.project.settings.name = "Other";
    requireOk(runExport(f.request(true)).status);
    CHECK(fs::exists(f.exportDir() / "Other_materials.json"));
    CHECK_FALSE(fs::exists(f.exportDir() / "Sample_materials.json"));
}

TEST_CASE("an export with tiling breakup and weathering writes them into the materials file", "[core][native][run][export][materials][look]") {
    Run f("nmore-look");
    f.request.project.settings.look.tilingBreakup = true;
    f.request.project.settings.look.weathering = Weathering{};
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    REQUIRE(fs::is_regular_file(report.materialsFile));
    const nlohmann::json file = nlohmann::json::parse(readTextFile(report.materialsFile));
    INFO(schemaProblem("export-materials.schema.json", file));
    CHECK(schemaProblem("export-materials.schema.json", file).empty());
    REQUIRE(file.contains("weathering"));
    CHECK(file["weathering"]["seed"] == 1);
}

TEST_CASE("an Unreal export writes the assembly file and a plain export removes it", "[core][native][run][export][profile][assembly]") {
    Run f("nmore-assembly");
    f.request.settings.profile = ExportProfile::Unreal;
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    REQUIRE(report.assemblyFile == f.exportDir() / "Square_assembly.json");
    REQUIRE(fs::is_regular_file(report.assemblyFile));
    CHECK(f.entries().count("Square_assembly.json") == 1);
    const ExportAssemblyRead read = readExportAssembly(report.assemblyFile);
    requireOk(read.status);
    CHECK(read.assembly.building == "Square");
    REQUIRE_FALSE(read.assembly.meshes.empty());
    const nlohmann::json written = nlohmann::json::parse(readTextFile(f.reportFile()));
    CHECK(written["assembly_file"] == pathToUtf8(report.assemblyFile));
    CHECK(reportProblem(f.reportFile()).empty());
    CHECK(readExportReport(f.folder).report.assemblyFile == report.assemblyFile);

    const ExportReport again = runExport(f.request);
    requireOk(again.status);
    CHECK(readExportAssembly(again.assemblyFile).assembly == read.assembly);

    f.request.settings.profile = ExportProfile::Plain;
    const ExportReport plain = runExport(f.request);
    requireOk(plain.status);
    CHECK(plain.assemblyFile.empty());
    CHECK(f.entries().count("Square_assembly.json") == 0);
}

TEST_CASE("a plain export never makes the kit or the gameplay data, even when asked", "[core][native][run][export][kit][profile]") {
    TestLibrary lib("nmore-plain-kit");
    Run f("nmore-plain-kit-run");
    f.request.library = lib.paths;
    f.request.kit = true;
    f.request.gameplay = true;
    ExportOptions options;
    options.links[std::string(kUnrealLinkId)].kit = true;
    options.links[std::string(kUnrealLinkId)].gameplay = true;
    requireOk(writeExportOptions(f.folder, options));
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    CHECK(report.profile == ExportProfile::Plain);
    CHECK_FALSE(report.kit.asked);
    CHECK_FALSE(report.kit.written);
    CHECK_FALSE(report.gameplay.enabled);
    CHECK(f.entries() == std::set<std::string>{"Square.glb", "Textures", "export_report.json", "Square_materials.json"});
    CHECK(reportProblem(f.reportFile()).empty());
    const ExportReportRead read = readExportReport(f.folder);
    requireOk(read.status);
    CHECK(read.report.profile == ExportProfile::Plain);
    CHECK(exportReportToJson(read.report) == exportReportToJson(report));
}

TEST_CASE("the kit is written with its layout when the options switch it on", "[core][native][run][export][kit]") {
    TestLibrary lib("nmore-kit");
    Run f("nmore-kit-run");
    f.request.library = lib.paths;
    f.askKit(true);
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    CHECK(report.profile == ExportProfile::Unreal);
    CHECK(report.kit.asked);
    CHECK(report.kit.written);
    CHECK(report.kit.skipped.empty());
    CHECK(report.kit.layoutFile == f.exportDir() / "Square_Kit_layout.json");
    CHECK(report.kit.pieces >= 2);
    CHECK(report.kit.placements >= report.kit.pieces);
    const nlohmann::json layout = nlohmann::json::parse(readTextFile(report.kit.layoutFile));
    INFO(schemaProblem("kit-layout.schema.json", layout));
    CHECK(schemaProblem("kit-layout.schema.json", layout).empty());
    CHECK(layout["pieces"].size() == static_cast<std::size_t>(report.kit.pieces));
    CHECK(layout["placements"].size() == static_cast<std::size_t>(report.kit.placements));
    CHECK(reportProblem(f.reportFile()).empty());
    const ExportReportRead read = readExportReport(f.folder);
    requireOk(read.status);
    CHECK(exportReportToJson(read.report) == exportReportToJson(report));
}

TEST_CASE("without a library the export goes on and says why the kit was left out", "[core][native][run][export][kit]") {
    Run f("nmore-kit-nolib");
    f.askKit(true);
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    CHECK(report.exported);
    CHECK(report.kit.asked);
    CHECK_FALSE(report.kit.written);
    CHECK(report.kit.skipped == "No library is set, so the kit was left out.");
    CHECK(f.entries().count("Square_Kit_layout.json") == 0);
    CHECK(reportProblem(f.reportFile()).empty());
}

TEST_CASE("switching the kit off removes the old kit files at the next export", "[core][native][run][export][kit]") {
    TestLibrary lib("nmore-kit-off");
    Run f("nmore-kit-off-run");
    f.request.library = lib.paths;
    f.askKit(true);
    requireOk(runExport(f.request).status);
    REQUIRE(fs::exists(f.exportDir() / "Square_Kit_layout.json"));

    f.askKit(false);
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    CHECK_FALSE(report.kit.asked);
    CHECK_FALSE(report.kit.written);
    CHECK_FALSE(fs::exists(f.exportDir() / "Square_Kit_layout.json"));
}

TEST_CASE("a check only run makes no kit", "[core][native][run][export][kit]") {
    TestLibrary lib("nmore-kit-check");
    Run f("nmore-kit-check-run");
    f.request.library = lib.paths;
    f.request.settings.write = false;
    f.askKit(true);
    requireOk(runExport(f.request).status);
    CHECK_FALSE(fs::exists(f.exportDir() / "Square_Kit_layout.json"));
}

TEST_CASE("a grouped project gets the kit too", "[core][native][run][export][kit]") {
    TestLibrary lib("nmore-kit-grouped");
    Run f("nmore-kit-grouped-run");
    f.makeGrouped();
    f.request.library = lib.paths;
    f.askKit(true);
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    CHECK(report.exporter == "grouped");
    CHECK(report.kit.written);
    CHECK(fs::exists(f.exportDir() / "Square_Kit_layout.json"));
}

TEST_CASE("a group named Kit keeps its file and the kit keeps its own", "[core][native][run][export][kit]") {
    TestLibrary lib("nmore-kit-name");
    Run f("nmore-kit-name-run");
    f.makeGrouped();
    f.request.library = lib.paths;
    f.request.settings.force = true;
    f.askKit(true);
    ExportOptions options;
    options.groups.renames = {{"structure", "Kit"}};
    requireOk(writeExportOptions(f.folder, options));
    const ExportReport first = runExport(f.request);
    requireOk(first.status);
    const ExportReport second = runExport(f.request);
    requireOk(second.status);
    CHECK(second.kit.written);
    CHECK(fs::exists(f.exportDir() / "Square_Kit_layout.json"));
    std::set<std::string> names;
    for (const fs::path& file : second.files) names.insert(file.filename().string());
    CHECK(names.size() == second.files.size());
    CHECK(names.count("Square_Kit.glb") + names.count("Square_Kit_2.glb") >= 1);
}

TEST_CASE("an Unreal export writes the kit and gameplay data it is asked for, and a plain one removes them", "[core][native][run][export][kit][profile]") {
    TestLibrary lib("nmore-unreal-asked");
    Run f("nmore-unreal-asked-run");
    f.request.library = lib.paths;
    f.request.settings.profile = ExportProfile::Unreal;
    f.request.kit = true;
    f.request.gameplay = true;
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    CHECK(report.kit.written);
    CHECK(report.gameplay.enabled);
    CHECK(f.entries().count("Square_Kit_layout.json") == 1);
    CHECK(f.entries().count("Square_gameplay.json") == 1);
    CHECK(f.entries().count("Square_assembly.json") == 1);
    const nlohmann::json written = nlohmann::json::parse(readTextFile(f.reportFile()));
    CHECK(written["profile"] == "unreal");
    CHECK(reportProblem(f.reportFile()).empty());

    f.request.settings.profile = ExportProfile::Plain;
    requireOk(runExport(f.request).status);
    CHECK(f.entries() == std::set<std::string>{"Square.glb", "Textures", "export_report.json", "Square_materials.json"});
}

TEST_CASE("the grouped export also writes gameplay data", "[core][native][run][export][gameplay]") {
    Run f("nmore-gameplay-grouped");
    f.makeGrouped();
    f.request.settings.profile = ExportProfile::Unreal;
    f.request.gameplay = true;
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    CHECK(report.gameplay.enabled);
    CHECK(fs::is_regular_file(f.exportDir() / "Square_gameplay.json"));
}

TEST_CASE("a blocked export leaves the gameplay file of the last good one", "[core][native][run][export][gameplay]") {
    SceneRun f("nmore-gameplay-blocked");
    ExportRequest request = f.request(true);
    request.settings.profile = ExportProfile::Unreal;
    request.gameplay = true;
    requireOk(runExport(request).status);
    const fs::path file = f.exportDir() / "Sample_gameplay.json";
    REQUIRE(fs::is_regular_file(file));
    request.settings.force = false;
    CHECK(runExport(request).status.code == ErrorCode::QualityFailed);
    CHECK(fs::is_regular_file(file));

    request.settings.force = true;
    request.gameplay = false;
    const ExportReport off = runExport(request);
    requireOk(off.status);
    CHECK_FALSE(off.gameplay.enabled);
    CHECK(off.gameplay.file.empty());
    CHECK_FALSE(fs::exists(file));
}

TEST_CASE("a saved edit that no longer applies is in the report notes", "[core][native][run][export][groups]") {
    Run f("nmore-notes");
    f.makeGrouped();
    ExportOptions options;
    options.groups.renames = {{"furniture_r9", "Gone"}};
    requireOk(writeExportOptions(f.folder, options));
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    REQUIRE(report.groupNotes.size() == 1);
    CHECK(report.groupNotes[0].find("furniture_r9") != std::string::npos);
    CHECK(reportProblem(f.reportFile()).empty());
    const nlohmann::json written = nlohmann::json::parse(readTextFile(f.reportFile()));
    CHECK(written["groups"]["notes"].size() == 1);
    CHECK(readExportReport(f.folder).report.groupNotes == report.groupNotes);
}

TEST_CASE("a group that gets no object is listed and not written", "[core][native][run][export][groups]") {
    Run f("nmore-empty-group");
    f.makeGrouped();
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    INFO(report.emptyGroups.size());
    REQUIRE_FALSE(report.emptyGroups.empty());
    for (const std::string& id : report.emptyGroups) {
        for (const ExportFileOutput& output : report.fileOutputs) CHECK(output.group != id);
    }
    CHECK(reportProblem(f.reportFile()).empty());
    const nlohmann::json written = nlohmann::json::parse(readTextFile(f.reportFile()));
    CHECK(written["groups"]["empty"] == nlohmann::json(report.emptyGroups));
    CHECK(readExportReport(f.folder).report.emptyGroups == report.emptyGroups);
}

TEST_CASE("a single project writes one group file as in milestone 10", "[core][native][run][export]") {
    Run f("nmore-single");
    requireOk(runExport(f.request).status);
    CHECK(f.entries() == std::set<std::string>{"Square.glb", "Textures", "export_report.json", "Square_materials.json"});
    const ExportReportRead read = readExportReport(f.folder);
    requireOk(read.status);
    REQUIRE(read.report.fileOutputs.size() == 1);
    CHECK(read.report.fileOutputs[0].group == "building");
    CHECK(read.report.fileOutputs[0].name == "Square");
}

TEST_CASE("a milestone 10 report still reads", "[core][native][run][export]") {
    Run f("nmore-old-report");
    requireOk(runExport(f.request).status);
    nlohmann::json written = nlohmann::json::parse(readTextFile(f.reportFile()));
    written.erase("groups");
    written.erase("kit");
    written.erase("profile");
    written["outputs"]["files"][0].erase("name");
    std::ofstream(f.reportFile(), std::ios::binary | std::ios::trunc) << written.dump(2);
    CHECK(reportProblem(f.reportFile()).empty());
    const ExportReportRead read = readExportReport(f.folder);
    requireOk(read.status);
    REQUIRE(read.report.fileOutputs.size() == 1);
    CHECK(read.report.fileOutputs[0].name.empty());
    CHECK(read.report.emptyGroups.empty());
    CHECK_FALSE(read.report.kit.asked);
    CHECK(read.report.profile == ExportProfile::Unreal);

    written["profile"] = "other";
    std::ofstream(f.reportFile(), std::ios::binary | std::ios::trunc) << written.dump(2);
    const ExportReportRead bad = readExportReport(f.folder);
    CHECK(bad.status.code == ErrorCode::BadFile);
    CHECK(bad.status.where == "/profile");
}

TEST_CASE("readExportReport knows every error code, the newest ones too", "[core][native][run][export]") {
    Run f("nmore-read-codes");
    fs::create_directories(f.exportDir());
    for (const ErrorCode code : allErrorCodes()) {
        if (code == ErrorCode::None) continue;
        ExportReport report;
        report.jobId = "export-00000001";
        report.startedAt = sessionNow();
        report.status = fail(code, "It failed.");
        std::ofstream(f.reportFile(), std::ios::binary | std::ios::trunc) << exportReportToJson(report).dump(2);
        const ExportReportRead read = readExportReport(f.folder);
        INFO(errorCodeName(code));
        requireOk(read.status);
        CHECK(read.report.status.code == code);
    }
}

TEST_CASE("readExportReport refuses a file that is not a report", "[core][native][run][export]") {
    Run f("nmore-read-bad");
    fs::create_directories(f.exportDir());
    std::ofstream(f.reportFile()) << "[1, 2]";
    CHECK(readExportReport(f.folder).status.code == ErrorCode::BadFile);
    std::ofstream(f.reportFile(), std::ios::trunc) << R"({"format": "plynth-export-report", "version": 1, "ok": true})";
    const ExportReportRead missing = readExportReport(f.folder);
    CHECK(missing.status.code == ErrorCode::BadFile);
    CHECK(missing.status.where == "/exported");
}

TEST_CASE("the expected bounds come from the plan that was built", "[core][native][run][export][checks]") {
    Run f("nmore-bounds");
    f.request.project.plan.floors[0].points[0].x -= 0.5;
    REQUIRE(planFingerprint(f.request.project) != planFingerprint(f.project));
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    CHECK(report.buildFingerprint == planFingerprint(f.project));
    CHECK(report.planFingerprint == planFingerprint(f.request.project));
    for (const QualityCheckResult& check : report.checks) {
        if (check.id == "scale") CHECK(check.status != QualityStatus::Fail);
    }
}

TEST_CASE("a failed build after a plan change does not make the build current", "[core][native][run][export]") {
    Run f("nmore-failed-build");
    const std::string built = planFingerprint(f.project);
    f.buildRequest.project.plan.floors[0].points[0].x -= 0.1;
    f.buildRequest.project.plan.floors[0].walls.clear();
    const BuildReport failed = runBuild(f.buildRequest);
    REQUIRE_FALSE(failed.status.ok());
    f.request.project = f.buildRequest.project;
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    CHECK(report.buildFingerprint == built);
}

TEST_CASE("a second export that is turned away leaves the running job's cancel marker", "[core][native][run][export][cancel]") {
    Run f("nmore-cancel-marker");
    const fs::path lock = f.folder / "build" / "build.lock";
    const ProcessIdentity me = currentProcess();
    const long long now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    std::ofstream(lock, std::ios::binary) << me.pid << " " << me.startKey << " " << now << "\n";
    const fs::path marker = f.folder / "build" / "cancel.request";
    std::ofstream(marker) << "cancel\n";
    CHECK(runExport(f.request).status.code == ErrorCode::InUse);
    CHECK(fs::exists(marker));
    CHECK(fs::exists(lock));
}

#include "../CatalogSupport.h"
#include "../MaterialCatalogSupport.h"
#include "../SchemaSupport.h"
#include "../SquareFixtures.h"
#include "../TestSupport.h"
#include "NativeTestScene.h"

#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/ExportGroups.h>
#include <plynth/core/LicenseReport.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/native/NativeBuild.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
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

// The square with a room, built in a project folder, with the request to export it. The sofa needs a library, which the
// build does not have.
struct BuiltSquare {
    explicit BuiltSquare(const std::string& tag, bool sofa = false) : tmp(tag)
    {
        folder = tmp.path() / "Project";
        fs::create_directories(folder);
        project = squareProjectWithWalls();
        project.settings.name = "Square";
        Room room;
        room.id = "r1";
        room.walls = {"w1", "w2", "w3", "w4"};
        project.plan.floors[0].rooms = {room};
        if (sofa) {
            Item item;
            item.id = "i1";
            item.asset = "sofa";
            item.room = "r1";
            item.x = 2.0;
            item.y = 2.0;
            item.size = ItemSize{2.0, 0.9, 0.85};
            project.plan.floors[0].items = {item};
        }
        build();
        request.projectFolder = folder;
        request.project = project;
        request.reuse = false;
    }

    void build()
    {
        BuildRequest r;
        r.projectFolder = folder;
        r.project = project;
        requireOk(runBuild(r).status);
    }

    // Puts problems into the report of the last build.
    void setProblems(const nlohmann::json& problems) const
    {
        const fs::path file = folder / "build" / "build.json";
        nlohmann::json json = nlohmann::json::parse(readTextFile(file));
        json["problems"] = problems;
        std::ofstream(file, std::ios::binary | std::ios::trunc) << json.dump(2);
        requireOk(readBuildReport(folder).status);
    }

    TempDir tmp;
    fs::path folder;
    Project project;
    ExportRequest request;
};

nlohmann::json problemOf(const char* code, const char* severity, const char* message, const char* object)
{
    nlohmann::json p = nlohmann::json::object();
    p["code"] = code;
    p["severity"] = severity;
    p["message"] = message;
    p["floor"] = "f1";
    p["object"] = object;
    p["step"] = "items";
    return p;
}

// A project whose build file is a scene written by hand, exported past the check of the missing build report.
struct SceneExport {
    explicit SceneExport(const std::string& tag) : dir(tag)
    {
        project = makeNewProject();
        project.settings.name = "Sample";
        scene = sampleScene(dir.path());
        scene.instances[2].library.reset();
        write();
    }

    void write()
    {
        fs::create_directories(buildFolder(dir.path()));
        requireOk(writeGlb(scene, buildFolder(dir.path()) / std::string(kBuildGlbFileName)));
    }

    fs::path linkOut() const { return buildFolder(dir.path()) / "links" / "unreal" / "out"; }

    ExportRequest request(ExportProfile profile = ExportProfile::Plain) const
    {
        ExportRequest r;
        r.projectFolder = dir.path();
        r.project = project;
        r.settings.force = true;
        r.settings.profile = profile;
        if (profile == ExportProfile::Unreal) r.outputFolder = linkOut();
        return r;
    }

    TempDir dir;
    Project project;
    NativeScene scene;
};

QualityCheckResult checkOf(const ExportReport& report, const std::string& id)
{
    const auto found = std::find_if(report.checks.begin(), report.checks.end(), [&](const QualityCheckResult& c) { return c.id == id; });
    REQUIRE(found != report.checks.end());
    return *found;
}

// Every file below a folder with its bytes, but the report, which every export writes anew.
std::map<std::string, std::string> contentsOf(const fs::path& folder)
{
    std::map<std::string, std::string> out;
    for (const auto& entry : fs::recursive_directory_iterator(folder)) {
        const std::string name = entry.path().lexically_relative(folder).generic_string();
        if (entry.is_regular_file() && name != "export_report.json") out[name] = readTextFile(entry.path());
    }
    return out;
}

// Checks that every file of an earlier look at a folder is still there with the same bytes.
void checkKept(const std::map<std::string, std::string>& before, const std::map<std::string, std::string>& after)
{
    for (const auto& [name, text] : before) {
        INFO(name);
        REQUIRE(after.count(name) == 1);
        CHECK(after.at(name) == text);
    }
}

}

TEST_CASE("an export of a plan changed since the build is blocked, in a file and in a send, unless it is forced", "[core][native][export][gate]")
{
    for (const ExportProfile profile : {ExportProfile::Plain, ExportProfile::Unreal}) {
        INFO(exportProfileName(profile));
        BuiltSquare f("gate-stale");
        f.request.settings.profile = profile;
        f.request.project.plan.floors[0].walls[0].thickness = 0.3;
        const ExportReport blocked = runExport(f.request);
        CHECK(blocked.status.code == ErrorCode::QualityFailed);
        CHECK(blocked.status.message.find("Build is up to date") != std::string::npos);
        CHECK_FALSE(blocked.exported);
        const QualityCheckResult current = checkOf(blocked, "build_current");
        CHECK(current.status == QualityStatus::Fail);
        CHECK(current.message == "The plan changed since the last build. Build the project again.");
        CHECK(checkOf(blocked, "build_complete").status == QualityStatus::Pass);
        CHECK_FALSE(fs::exists(f.folder / "export" / "Square_materials.json"));

        f.request.settings.force = true;
        const ExportReport forced = runExport(f.request);
        requireOk(forced.status);
        CHECK(forced.exported);
        CHECK(forced.overridden == std::vector<std::string>{"build_current"});

        f.project = f.request.project;
        f.build();
        f.request.settings.force = false;
        const ExportReport built = runExport(f.request);
        requireOk(built.status);
        CHECK(checkOf(built, "build_current").status == QualityStatus::Pass);
    }
}

TEST_CASE("an export without a build report is blocked", "[core][native][export][gate]")
{
    BuiltSquare f("gate-no-report");
    fs::remove(f.folder / "build" / "build.json");
    const ExportReport report = runExport(f.request);
    CHECK(report.status.code == ErrorCode::QualityFailed);
    CHECK(checkOf(report, "build_current").message == "There is no build report. Build the project first.");
}

TEST_CASE("a build with errors blocks an export and each finding names what was left out", "[core][native][export][gate]")
{
    BuiltSquare f("gate-errors");
    nlohmann::json problems = nlohmann::json::array();
    problems.push_back(problemOf("asset_load_failed", "error", "The asset sofa could not be read.", "i3"));
    problems.push_back(problemOf("thin_wall", "warning", "A wall is thin.", "w1"));
    f.setProblems(problems);

    const ExportReport blocked = runExport(f.request);
    CHECK(blocked.status.code == ErrorCode::QualityFailed);
    const QualityCheckResult complete = checkOf(blocked, "build_complete");
    CHECK(complete.status == QualityStatus::Fail);
    CHECK(complete.message == "The last build had 1 error.");
    REQUIRE(complete.findings.size() == 1);
    CHECK(complete.findings[0].planId == "i3");
    CHECK(complete.findings[0].message == "The asset sofa could not be read.");
    f.request.settings.force = true;
    CHECK(runExport(f.request).overridden == std::vector<std::string>{"build_complete"});
}

TEST_CASE("furniture left out because there is no library blocks a file and only warns in a send", "[core][native][export][gate]")
{
    BuiltSquare f("gate-no-library", true);
    const ExportReport plain = runExport(f.request);
    CHECK(plain.status.code == ErrorCode::QualityFailed);
    CHECK(checkOf(plain, "build_complete").status == QualityStatus::Fail);
    f.request.settings.profile = ExportProfile::Unreal;
    const ExportReport sent = runExport(f.request);
    requireOk(sent.status);
    CHECK(checkOf(sent, "build_complete").status == QualityStatus::Warning);
}

TEST_CASE("a build with errors after a good send makes the next send look again", "[core][native][export][gate][reuse]")
{
    BuiltSquare f("gate-kept-errors");
    f.request.settings.profile = ExportProfile::Unreal;
    f.request.reuse = true;
    requireOk(runExport(f.request).status);
    REQUIRE(runExport(f.request).kept);
    nlohmann::json problems = nlohmann::json::array();
    problems.push_back(problemOf("cut_failed", "error", "The door could not be cut.", "o1"));
    f.setProblems(problems);
    CHECK(runExport(f.request).status.code == ErrorCode::QualityFailed);
}

TEST_CASE("an export whose files would have a path Windows cannot write is refused before it starts", "[core][native][export][gate]")
{
    BuiltSquare f("gate-long");
    f.request.settings.profile = ExportProfile::Unreal;
    f.request.outputFolder = f.folder / std::string(200, 'x');
    const ExportReport report = runExport(f.request);
    CHECK(report.status.code == ErrorCode::PathTooLong);
    CHECK_FALSE(fs::exists(f.request.outputFolder));
    CHECK_FALSE(fs::exists(f.folder / "build" / "build.lock"));
}

TEST_CASE("the license switch and the class of a material make a repeated send new", "[core][native][export][reuse]")
{
    SceneExport f("gate-stamp");
    MaterialTestLibrary lib("gate-stamp-library");
    lib.add("red_brick", "Red brick");
    UsedItems used;
    used.planFingerprint = "abc";
    used.materials = {"red_brick"};
    requireOk(writeUsedItems(buildFolder(f.dir.path()) / std::string(kUsedItemsFileName), used));
    f.scene.materials[0].library = "red_brick";
    f.write();
    ExportRequest r = f.request(ExportProfile::Unreal);
    r.library = lib.paths;
    requireOk(runExport(r).status);
    REQUIRE(runExport(r).kept);

    MaterialEdit edit;
    edit.materialClass = MaterialClass::Metal;
    requireOk(lib.catalog->editMaterial("red_brick", edit));
    const ExportReport classed = runExport(r);
    requireOk(classed.status);
    CHECK_FALSE(classed.kept);
    CHECK(readTextFile(classed.materialsFile).find("\"class\": \"metal\"") != std::string::npos);
    REQUIRE(runExport(r).kept);

    ExportOptions options;
    options.licenses.enabled = true;
    requireOk(writeExportOptions(f.dir.path(), options));
    const ExportReport licensed = runExport(r);
    requireOk(licensed.status);
    CHECK_FALSE(licensed.kept);
    CHECK(licensed.licenses.written);
    CHECK(fs::is_regular_file(licensed.licenses.jsonFile));
    CHECK(runExport(r).kept);
}

TEST_CASE("a send that cannot replace a file keeps every file of the last one", "[core][native][export][atomic]")
{
    SceneExport f("gate-atomic");
    ExportRequest r = f.request(ExportProfile::Unreal);
    r.reuse = false;
    requireOk(runExport(r).status);
    const std::map<std::string, std::string> before = contentsOf(f.linkOut());
    REQUIRE(before.count("Sample_materials.json") == 1);
    REQUIRE(before.count("Textures/wall.png") == 1);

    // The second building has one wall less, another colour and no picture, so its files differ from the first one's.
    f.scene.instances.erase(f.scene.instances.begin());
    f.scene.materials[0].textures.clear();
    f.scene.materials[0].baseColour = {0.1f, 0.2f, 0.3f, 1.0f};
    f.write();
    // Another program holds the materials file open, so it cannot be moved out of the way.
    const HANDLE holder = CreateFileW((f.linkOut() / "Sample_materials.json").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
    REQUIRE(holder != INVALID_HANDLE_VALUE);
    const ExportReport failed = runExport(r);
    CloseHandle(holder);
    CHECK(failed.status.code == ErrorCode::CannotWrite);
    CHECK_FALSE(failed.exported);
    CHECK(failed.materialsFile == f.linkOut() / "Sample_materials.json");
    checkKept(before, contentsOf(f.linkOut()));
    CHECK_FALSE(fs::exists(f.linkOut() / ".staging"));
    CHECK_FALSE(fs::exists(f.linkOut() / ".staging-old"));

    requireOk(runExport(r).status);
    CHECK_FALSE(fs::exists(f.linkOut() / "Textures" / "wall.png"));
    CHECK_FALSE(fs::exists(f.linkOut() / ".staging-old"));
}

TEST_CASE("a blocked send leaves the mesh files and pictures the last one needs", "[core][native][export][atomic]")
{
    SceneExport f("gate-blocked-files");
    ExportRequest r = f.request(ExportProfile::Unreal);
    r.reuse = false;
    requireOk(runExport(r).status);
    const std::map<std::string, std::string> before = contentsOf(f.linkOut());
    f.scene.instances.pop_back();
    f.scene.materials[0].textures.clear();
    f.write();
    r.settings.force = false;
    CHECK(runExport(r).status.code == ErrorCode::QualityFailed);
    checkKept(before, contentsOf(f.linkOut()));
}

TEST_CASE("the report of a plain export lists the meshes, slots and lightmaps of each file and what readers make of it", "[core][native][export][report]")
{
    SceneExport f("gate-report-plain");
    const ExportReport report = runExport(f.request());
    requireOk(report.status);
    REQUIRE(report.fileOutputs.size() == 1);
    const ExportFileOutput& file = report.fileOutputs[0];
    REQUIRE(file.meshes.size() == 2);
    CHECK(file.slotCount == 4);
    CHECK(file.meshes[0].name == "Big");
    CHECK(file.meshes[0].triangles == 12);
    CHECK(file.meshes[0].slotNames == std::vector<std::string>{"wall", "trim"});
    CHECK(file.meshes[0].collision == "none");
    CHECK(file.meshes[0].hash.size() == 40);
    CHECK(file.meshes[1].name == "Small");
    CHECK(report.lightmapMeshes == 2);
    CHECK(report.collisionObjects == 0);
    CHECK(report.reusedFiles == 0);
    REQUIRE_FALSE(report.formatNotes.empty());
    CHECK((report.formatNotes[0].find("inside each GLB") != std::string::npos) == report.embedded);
    const QualityCheckResult written = checkOf(report, "fbx_scale");
    INFO((written.findings.empty() ? written.message : written.findings[0].message));
    CHECK(written.status == QualityStatus::Pass);

    // The file carries the maps the report counts.
    const GlbRead read = readGlb(report.files[0]);
    requireOk(read.status);
    for (const NativeMesh& mesh : read.scene.meshes) {
        REQUIRE(mesh.uvs.size() == 2);
        CHECK(mesh.uvs[1].size() == mesh.positions.size());
    }
    const ExportReportRead again = readExportReport(f.dir.path());
    requireOk(again.status);
    CHECK(exportReportToJson(again.report) == exportReportToJson(report));
    CHECK(schemaProblem("export-report.schema.json", nlohmann::json::parse(readTextFile(report.reportFile))) == "");

    ExportRequest inside = f.request();
    inside.embedTextures = true;
    const ExportReport embedded = runExport(inside);
    requireOk(embedded.status);
    REQUIRE_FALSE(embedded.formatNotes.empty());
    CHECK(embedded.formatNotes[0].find("inside each GLB") != std::string::npos);
}

TEST_CASE("the report of a send counts its collision, lightmaps and the files it did not write again", "[core][native][export][report]")
{
    SceneExport f("gate-report-link");
    ExportRequest r = f.request(ExportProfile::Unreal);
    const ExportReport first = runExport(r);
    requireOk(first.status);
    // One hull each for the two cubes; the far version is not counted.
    CHECK(first.collisionObjects == 2);
    CHECK(first.lightmapMeshes == 2);
    CHECK(first.reusedFiles == 0);
    CHECK(first.reusedTextures == 0);
    CHECK(first.formatNotes.empty());
    const QualityCheckResult written = checkOf(first, "fbx_scale");
    INFO((written.findings.empty() ? written.message : written.findings[0].message));
    CHECK(written.status == QualityStatus::Pass);
    CHECK(checkOf(first, "kit_file").status == QualityStatus::Skipped);
    const nlohmann::json bundle = nlohmann::json::parse(readTextFile(first.linkBundleFile));
    CHECK(bundle.at("settings").at("lightmap_uvs") == true);

    // Another colour makes the send new, but the cubes and the picture are what they were.
    f.scene.materials[1].baseColour = {0.1f, 0.2f, 0.3f, 1.0f};
    f.write();
    const ExportReport second = runExport(r);
    requireOk(second.status);
    CHECK_FALSE(second.kept);
    CHECK(second.reusedFiles >= 2);
    CHECK(second.reusedTextures == 1);
    CHECK(schemaProblem("export-report.schema.json", nlohmann::json::parse(readTextFile(second.reportFile))) == "");
}

TEST_CASE("a plain export of an unchanged building keeps its files, and a small change writes only what changed", "[core][native][export][reuse]")
{
    BuiltSquare f("gate-plain-reuse");
    f.request.reuse = true;
    f.request.project.settings.exportMode = ExportMode::Grouped;
    const ExportReport first = runExport(f.request);
    requireOk(first.status);
    CHECK_FALSE(first.kept);
    CHECK(first.reusedFiles == 0);
    REQUIRE(first.files.size() >= 2);
    CHECK_FALSE(fs::exists(f.folder / "export" / "export_stamp.txt"));
    const ExportReport second = runExport(f.request);
    requireOk(second.status);
    CHECK(second.kept);
    CHECK(second.files == first.files);

    // A file the user deleted is made again and the others stay as they are.
    fs::remove(first.files[0]);
    const ExportReport third = runExport(f.request);
    requireOk(third.status);
    CHECK_FALSE(third.kept);
    CHECK(fs::is_regular_file(first.files[0]));
    CHECK(third.reusedFiles == static_cast<int>(first.files.size()) - 1);
    CHECK_FALSE(third.fileOutputs[0].reused);
    CHECK(third.fileOutputs[1].reused);

    f.request.reuse = false;
    const ExportReport all = runExport(f.request);
    requireOk(all.status);
    CHECK_FALSE(all.kept);
    CHECK(all.reusedFiles == 0);
}

TEST_CASE("the kit check looks at the kit of a send", "[core][native][export][kit]")
{
    TestLibrary lib("gate-kit-library");
    BuiltSquare f("gate-kit");
    f.request.library = lib.paths;
    f.request.settings.profile = ExportProfile::Unreal;
    f.request.kit = true;
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    REQUIRE(report.kit.written);
    const QualityCheckResult kit = checkOf(report, "kit_file");
    INFO((kit.findings.empty() ? kit.message : kit.findings[0].message));
    CHECK(kit.status == QualityStatus::Pass);
}

TEST_CASE("a check only run says the file checks did not run and makes no lightmaps", "[core][native][export][report]")
{
    BuiltSquare f("gate-check-only");
    f.request.settings.write = false;
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    CHECK(checkOf(report, "fbx_scale").status == QualityStatus::Skipped);
    CHECK(checkOf(report, "build_current").status == QualityStatus::Pass);
    CHECK(report.lightmapMeshes == 0);
}

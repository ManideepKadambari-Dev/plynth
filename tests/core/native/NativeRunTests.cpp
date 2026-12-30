#include "../SchemaSupport.h"
#include "../SquareFixtures.h"
#include "../TestSupport.h"

#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/ExportGroups.h>
#include <plynth/core/LicenseReport.h>
#include <plynth/core/Process.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/native/GlbReader.h>
#include <plynth/core/native/NativeBuild.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <stop_token>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// The square with room r1, a sofa and a ceiling light.
Project litSquare()
{
    Project p = squareProjectWithWalls();
    p.settings.name = "Square";
    Room r;
    r.id = "r1";
    r.walls = {"w1", "w2", "w3", "w4"};
    p.plan.floors[0].rooms = {r};
    LightMarker light;
    light.id = "l1";
    light.room = "r1";
    light.x = 2.0;
    light.y = 2.0;
    light.z = 2.9;
    p.plan.floors[0].lights = {light};
    return p;
}

// A project folder with a native build of the lit square, and the requests to build and export it again.
struct Run {
    explicit Run(const std::string& tag, bool built = true) : tmp(tag)
    {
        folder = tmp.path() / "Project";
        fs::create_directories(folder);
        project = litSquare();
        buildRequest.projectFolder = folder;
        buildRequest.project = project;
        request.projectFolder = folder;
        request.project = project;
        request.reuse = false;
        if (built) requireOk(runBuild(buildRequest).status);
    }

    fs::path lockFile() const { return folder / "build" / "build.lock"; }
    fs::path buildReportFile() const { return folder / "build" / "build.json"; }
    fs::path exportDir() const { return folder / "export"; }
    fs::path exportReportFile() const { return exportDir() / "export_report.json"; }

    std::set<std::string> exportEntries() const
    {
        std::set<std::string> names;
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(exportDir(), ec)) names.insert(entry.path().filename().string());
        return names;
    }

    TempDir tmp;
    fs::path folder;
    Project project;
    BuildRequest buildRequest;
    ExportRequest request;
};

// Writes a lock file as a running build would, for a process and a time.
void writeLock(const fs::path& file, const ProcessIdentity& who, long long epoch)
{
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << who.pid << " " << who.startKey << " " << epoch << "\n";
}

long long epochNow()
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string fileProblem(const std::string& schema, const fs::path& file)
{
    return schemaProblem(schema, nlohmann::json::parse(readTextFile(file)));
}

}

TEST_CASE("runBuild writes the glb and the report, and goes through the stages", "[core][native][run][build]") {
    Run f("nrun-build", false);
    std::vector<BuildStage> stages;
    int steps = 0;
    const BuildReport report = runBuild(f.buildRequest, [&](const BuildProgress& p) {
        if (stages.empty() || stages.back() != p.stage) stages.push_back(p.stage);
        if (p.stage == BuildStage::Building && !p.blender.step.empty()) {
            ++steps;
            REQUIRE(p.blender.index >= 1);
            REQUIRE(p.blender.count >= p.blender.index);
        }
    });
    requireOk(report.status);
    CHECK(stages == std::vector<BuildStage>{BuildStage::Preparing, BuildStage::Building, BuildStage::Finishing, BuildStage::Done});
    CHECK(steps > 3);
    CHECK(report.jobId.rfind("build-", 0) == 0);
    CHECK(report.planFingerprint == planFingerprint(f.project));
    CHECK(report.glbFile == f.folder / "build" / "building.glb");
    CHECK(fs::exists(report.glbFile));
    CHECK(report.objects > 0);
    CHECK(report.triangles > 0);
    CHECK(report.steps.front().step == "check");
    CHECK(report.steps.back().step == "write_glb");
    CHECK_FALSE(fs::exists(f.lockFile()));
    CHECK(fileProblem("build-report.schema.json", f.buildReportFile()) == "");
}

TEST_CASE("runBuild refuses before doing anything", "[core][native][run][build]") {
    TempDir tmp("nrun-refuse");
    BuildRequest request;
    request.projectFolder = tmp.path() / "Missing";
    request.project = litSquare();
    CHECK(runBuild(request).status.code == ErrorCode::NotFound);

    request.projectFolder = tmp.path();
    request.project = makeNewProject();
    const BuildReport empty = runBuild(request);
    CHECK(empty.status.code == ErrorCode::InvalidValue);
    CHECK_FALSE(fs::exists(tmp.path() / "build"));
}

TEST_CASE("a fresh lock held by a live process is in_use", "[core][native][run][build]") {
    Run f("nrun-locked", false);
    writeLock(f.lockFile(), currentProcess(), epochNow());
    const BuildReport report = runBuild(f.buildRequest);
    CHECK(report.status.code == ErrorCode::InUse);
    CHECK(fs::exists(f.lockFile()));
    CHECK_FALSE(fs::exists(f.buildReportFile()));
}

TEST_CASE("a second build that is turned away leaves the running build's cancel marker", "[core][native][run][build][cancel]") {
    Run f("nrun-cancel-kept", false);
    writeLock(f.lockFile(), currentProcess(), epochNow());
    const fs::path marker = f.lockFile().parent_path() / "cancel.request";
    std::ofstream(marker) << "cancel\n";
    CHECK(runBuild(f.buildRequest).status.code == ErrorCode::InUse);
    CHECK(fs::exists(marker));
    CHECK(fs::exists(f.lockFile()));
}

TEST_CASE("a lock with an old time or a dead process is taken over", "[core][native][run][build]") {
    Run f("nrun-stale", false);
    writeLock(f.lockFile(), currentProcess(), epochNow() - 7200);
    fs::last_write_time(f.lockFile(), fs::file_time_type::clock::now() - std::chrono::hours(2));
    requireOk(runBuild(f.buildRequest).status);
    CHECK_FALSE(fs::exists(f.lockFile()));

    writeLock(f.lockFile(), ProcessIdentity{999999, 1}, epochNow());
    requireOk(runBuild(f.buildRequest).status);
    CHECK_FALSE(fs::exists(f.lockFile()));
}

TEST_CASE("stopping a build gives cancelled and removes the lock", "[core][native][run][build][cancel]") {
    Run f("nrun-stop", false);
    std::stop_source source;
    source.request_stop();
    const BuildReport report = runBuild(f.buildRequest, {}, source.get_token());
    CHECK(report.status.code == ErrorCode::Cancelled);
    CHECK_FALSE(fs::exists(f.lockFile()));
}

TEST_CASE("built-plan.json and used-items.json describe the last successful build", "[core][native][run][build]") {
    Run f("nrun-built-plan");
    const fs::path planFile = f.folder / "build" / "built-plan.json";
    const PlanRead read = planFromJson(Json::parse(readTextFile(planFile))["plan"]);
    requireOk(read.status);
    CHECK(read.plan == f.project.plan);

    const UsedItemsRead used = readUsedItems(f.folder / "build" / "used-items.json");
    requireOk(used.status);
    CHECK(used.items.planFingerprint == planFingerprint(f.project));
    CHECK(std::is_sorted(used.items.assets.begin(), used.items.assets.end()));
    CHECK(std::is_sorted(used.items.materials.begin(), used.items.materials.end()));
    CHECK(fileProblem("used-items.schema.json", f.folder / "build" / "used-items.json") == "");
}

TEST_CASE("the walls are rounded by the project's bevel width and a change of it makes the build out of date", "[core][native][run][build][look]") {
    Run f("nrun-bevel");
    // How near the walls come to their sharp outer corner at (-0.1, 0.1): the middle of an arc of width w is w times the
    // square root of 2 less 1 away from it.
    const auto nearest = [&] {
        const GlbRead read = readGlb(f.folder / "build" / "building.glb");
        requireOk(read.status);
        double best = 1e300;
        for (const NativeInstance& instance : read.scene.instances) {
            if (instance.kind != "walls") continue;
            for (const Float3& p : read.scene.meshes[instance.mesh].positions) {
                best = std::min(best, std::hypot(p.x + instance.transform[12] + 0.1, p.y + instance.transform[13] - 0.1));
            }
        }
        return best;
    };
    CHECK(nearest() == Catch::Approx(0.01 * (std::sqrt(2.0) - 1.0)).margin(5e-5));
    const std::string before = planFingerprint(f.project);
    f.buildRequest.project.settings.look.bevel = 0.04;
    CHECK(planFingerprint(f.buildRequest.project) != before);
    requireOk(runBuild(f.buildRequest).status);
    CHECK(nearest() == Catch::Approx(0.04 * (std::sqrt(2.0) - 1.0)).margin(5e-5));
    CHECK(nlohmann::json::parse(readTextFile(f.folder / "build" / "built-plan.json"))["wall_rounding"] == 0.04);
    // The walls still match the plan, also when the project's width was changed and nothing was built since.
    f.request.project = f.buildRequest.project;
    CHECK(runExport(f.request).passed());
    f.request.project.settings.look.bevel.reset();
    f.request.settings.force = true;
    CHECK(runExport(f.request).overridden == std::vector<std::string>{"build_current"});
    // A build that rounds nothing leaves the corner where the plan has it.
    f.buildRequest.project.settings.look.bevel.reset();
    f.buildRequest.settings.bevelWidth = 0.0;
    requireOk(runBuild(f.buildRequest).status);
    CHECK(nearest() == Catch::Approx(0.0).margin(5e-5));
}

TEST_CASE("readBuildReport gives back the report that was written", "[core][native][run][build]") {
    Run f("nrun-read-report");
    const BuildReportRead read = readBuildReport(f.folder);
    requireOk(read.status);
    const BuildReport& r = read.report;
    CHECK(r.planFingerprint == planFingerprint(f.project));
    CHECK(r.glbFile == f.folder / "build" / "building.glb");
    CHECK(r.objects > 0);
    CHECK(r.triangles > 0);
    CHECK(r.steps.size() > 3);
    CHECK(buildReportToJson(r) == buildReportToJson(read.report));
}

TEST_CASE("readBuildReport rejects a failed report with no error, and a file that is not a report", "[core][native][run][build]") {
    Run f("nrun-bad-report");
    nlohmann::json json = nlohmann::json::parse(readTextFile(f.buildReportFile()));
    json["ok"] = false;
    json.erase("error");
    std::ofstream(f.buildReportFile(), std::ios::binary | std::ios::trunc) << json.dump();
    CHECK(readBuildReport(f.folder).status.code == ErrorCode::BadFile);

    std::ofstream(f.buildReportFile(), std::ios::binary | std::ios::trunc) << "[1]";
    CHECK(readBuildReport(f.folder).status.code == ErrorCode::BadFile);
    fs::remove(f.buildReportFile());
    CHECK(readBuildReport(f.folder).status.code == ErrorCode::NotFound);
}

TEST_CASE("the build report keeps counts and the problems of core", "[core][native][run][build]") {
    Run f("nrun-counts");
    const BuildReportRead read = readBuildReport(f.folder);
    requireOk(read.status);
    CHECK(read.report.counts.wallSolids > 0);
    CHECK(read.report.counts.rooms == 1);
    const nlohmann::json json = buildReportToJson(read.report);
    CHECK(json.at("counts").at("rooms") == 1);
    CHECK(json.at("outputs").at("glb_file").is_string());
    CHECK_FALSE(json.contains("blender_version"));
    CHECK_FALSE(json.contains("engine"));
}

TEST_CASE("runExport writes the glb, the materials file and the report", "[core][native][run][export]") {
    Run f("nrun-export");
    std::vector<ExportStage> stages;
    const ExportReport report = runExport(f.request, [&](const ExportProgress& p) {
        if (stages.empty() || stages.back() != p.stage) stages.push_back(p.stage);
    });
    requireOk(report.status);
    CHECK(stages == std::vector<ExportStage>{ExportStage::Preparing, ExportStage::Building, ExportStage::Finishing, ExportStage::Done});
    CHECK(report.exported);
    CHECK_FALSE(report.checkedOnly);
    CHECK_FALSE(report.forced);
    CHECK(report.overridden.empty());
    CHECK(report.exporter == "single");
    CHECK(report.format == "glb");
    CHECK(report.jobId.rfind("export-", 0) == 0);
    CHECK(report.planFingerprint == planFingerprint(f.project));
    CHECK(report.buildFingerprint == planFingerprint(f.project));
    REQUIRE(report.files.size() == 1);
    CHECK(report.files[0] == f.exportDir() / "Square.glb");
    CHECK(fs::exists(report.files[0]));
    CHECK(report.reportFile == f.exportReportFile());
    CHECK(report.objects > 0);
    CHECK(report.triangles > 0);
    CHECK(report.steps.front().step == "prepare");
    CHECK(report.passed());
    REQUIRE(report.checks.size() > 2);
    CHECK(report.checks[0].id == "build_current");
    CHECK(report.checks[0].status == QualityStatus::Pass);
    CHECK(report.checks[1].id == "build_complete");
    CHECK(report.checks[1].status == QualityStatus::Pass);
    CHECK_FALSE(fs::exists(f.lockFile()));
    CHECK_FALSE(fs::exists(f.exportDir() / ".staging"));
    CHECK(fileProblem("export-report.schema.json", f.exportReportFile()) == "");
    CHECK(fs::exists(report.materialsFile));
}

TEST_CASE("runExport refuses before doing anything", "[core][native][run][export]") {
    TempDir tmp("nrun-export-refuse");
    ExportRequest request;
    request.projectFolder = tmp.path() / "Missing";
    request.project = litSquare();
    CHECK(runExport(request).status.code == ErrorCode::NotFound);

    request.projectFolder = tmp.path();
    const ExportReport noBuild = runExport(request);
    CHECK(noBuild.status.code == ErrorCode::NotFound);
    CHECK(noBuild.status.message.find("Build the project first.") != std::string::npos);
    CHECK_FALSE(fs::exists(tmp.path() / "export"));
}

TEST_CASE("a fresh build lock is in use and left alone by an export", "[core][native][run][export]") {
    Run f("nrun-export-locked");
    writeLock(f.lockFile(), currentProcess(), epochNow());
    const fs::path marker = f.lockFile().parent_path() / "cancel.request";
    std::ofstream(marker) << "cancel\n";
    CHECK(runExport(f.request).status.code == ErrorCode::InUse);
    CHECK(fs::exists(f.lockFile()));
    CHECK(fs::exists(marker));
    CHECK_FALSE(fs::exists(f.exportDir()));
}

TEST_CASE("stopping an export gives cancelled and removes the staging folder and the lock", "[core][native][run][export][cancel]") {
    Run f("nrun-export-stop");
    std::stop_source source;
    source.request_stop();
    const ExportReport report = runExport(f.request, {}, source.get_token());
    CHECK(report.status.code == ErrorCode::Cancelled);
    CHECK_FALSE(fs::exists(f.lockFile()));
    CHECK_FALSE(fs::exists(f.exportDir() / ".staging"));
}

TEST_CASE("a second export replaces the files and removes the old ones the report listed", "[core][native][run][export]") {
    Run f("nrun-export-twice");
    requireOk(runExport(f.request).status);
    std::ofstream(f.exportDir() / "stale.txt") << "x";
    // A new name is a change of the project, so it is built first.
    f.request.project.settings.name = "Renamed";
    f.buildRequest.project = f.request.project;
    requireOk(runBuild(f.buildRequest).status);
    const ExportReport second = runExport(f.request);
    requireOk(second.status);
    const std::set<std::string> names = f.exportEntries();
    CHECK(names.count("Renamed.glb") == 1);
    CHECK(names.count("Square.glb") == 0);
    CHECK(names.count("export_report.json") == 1);
    CHECK(names.count("stale.txt") == 1);
}

TEST_CASE("write false only checks and moves nothing", "[core][native][run][export]") {
    Run f("nrun-export-check");
    f.request.settings.write = false;
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    CHECK(report.checkedOnly);
    CHECK_FALSE(report.exported);
    CHECK(report.files.empty());
    CHECK_FALSE(report.checks.empty());
    CHECK_FALSE(fs::exists(f.exportDir() / "Square.glb"));
}

TEST_CASE("the native export writes glb only and refuses another format", "[core][native][run][export]") {
    Run f("nrun-export-format");
    f.request.format = "fbx";
    const ExportReport report = runExport(f.request);
    CHECK(report.status.code == ErrorCode::InvalidValue);
    CHECK_FALSE(fs::exists(f.exportDir() / "Square.fbx"));
    f.request.format = "glb";
    requireOk(runExport(f.request).status);
}

TEST_CASE("readExportReport gives back the report that was written", "[core][native][run][export]") {
    Run f("nrun-export-read");
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    const ExportReportRead read = readExportReport(f.folder);
    requireOk(read.status);
    CHECK(read.report.exported);
    CHECK(read.report.files == report.files);
    CHECK(read.report.planFingerprint == report.planFingerprint);
    CHECK(read.report.triangles == report.triangles);
    CHECK(exportReportToJson(read.report) == exportReportToJson(report));

    std::ofstream(f.exportReportFile(), std::ios::binary | std::ios::trunc) << "{}";
    CHECK(readExportReport(f.folder).status.code == ErrorCode::BadFile);
    fs::remove(f.exportReportFile());
    CHECK(readExportReport(f.folder).status.code == ErrorCode::NotFound);
}

TEST_CASE("a grouped project exports one file per group", "[core][native][run][export][groups]") {
    Run f("nrun-export-groups");
    f.request.project.settings.exportMode = ExportMode::Grouped;
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    CHECK(report.exporter == "grouped");
    CHECK(report.files.size() > 1);
    for (const fs::path& file : report.files) CHECK(fs::exists(file));
    CHECK(fileProblem("export-report.schema.json", f.exportReportFile()) == "");
}

TEST_CASE("saved group edits rename the file and the next export removes the old one", "[core][native][run][export][groups]") {
    Run f("nrun-export-rename");
    f.request.project.settings.exportMode = ExportMode::Grouped;
    const ExportReport first = runExport(f.request);
    requireOk(first.status);
    REQUIRE_FALSE(first.fileOutputs.empty());
    const std::string id = first.fileOutputs[0].group;
    ExportOptions options;
    options.groups.renames.push_back(ExportGroupRename{id, "Moved"});
    requireOk(writeExportOptions(f.folder, options));
    const ExportReport second = runExport(f.request);
    requireOk(second.status);
    bool renamed = false;
    for (const fs::path& file : second.files) renamed = renamed || file.filename().string().find("Moved") != std::string::npos;
    CHECK(renamed);
    CHECK_FALSE(fs::exists(first.files[0]));
}

TEST_CASE("a bad options file stops a grouped export before anything is written", "[core][native][run][export][groups]") {
    Run f("nrun-export-bad-options");
    f.request.project.settings.exportMode = ExportMode::Grouped;
    fs::create_directories(f.folder);
    std::ofstream(f.folder / "export-options.json", std::ios::binary) << "{ not json";
    const ExportReport report = runExport(f.request);
    CHECK(report.status.code == ErrorCode::BadFile);
    CHECK_FALSE(fs::exists(f.exportDir() / "Square.glb"));
}

TEST_CASE("an export with gameplay data on writes the file and reports it", "[core][native][run][export][gameplay]") {
    Run f("nrun-gameplay");
    f.request.settings.profile = ExportProfile::Unreal;
    f.request.gameplay = true;
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    CHECK(report.gameplay.enabled);
    const fs::path file = f.exportDir() / "Square_gameplay.json";
    CHECK(report.gameplay.file == file);
    CHECK(report.gameplay.rooms == 1);
    CHECK(report.gameplay.lights == 1);
    REQUIRE(fs::is_regular_file(file));
    const nlohmann::json written = nlohmann::json::parse(readTextFile(file));
    CHECK(schemaProblem("gameplay.schema.json", written) == "");
    CHECK(written["project"] == "Square");
    CHECK(written["lights"][0]["position"][2] == 2.9);
    CHECK(fileProblem("export-report.schema.json", f.exportReportFile()) == "");
    const ExportReportRead read = readExportReport(f.folder);
    requireOk(read.status);
    CHECK(read.report.gameplay.lights == 1);

    f.request.gameplay = false;
    const ExportReport off = runExport(f.request);
    requireOk(off.status);
    CHECK_FALSE(off.gameplay.enabled);
    CHECK_FALSE(fs::exists(file));
}

TEST_CASE("the plain export leaves the gameplay data out and removes an old file", "[core][native][run][export][gameplay]") {
    Run f("nrun-gameplay-plain");
    f.request.gameplay = true;
    fs::create_directories(f.exportDir());
    const fs::path file = f.exportDir() / "Square_gameplay.json";
    std::ofstream(file) << "{}";
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    CHECK_FALSE(report.gameplay.enabled);
    CHECK_FALSE(fs::exists(file));
}

TEST_CASE("an export with the license report on writes both files, and off removes them", "[core][native][run][export][licenses]") {
    Run f("nrun-licenses");
    ExportOptions options;
    options.licenses.enabled = true;
    requireOk(writeExportOptions(f.folder, options));
    requireOk(writeUsedItems(f.folder / "build" / "used-items.json", {"abc", {"sofa"}, {"oak_planks"}}));
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    const fs::path json = f.exportDir() / "Square_licenses.json";
    const fs::path text = f.exportDir() / "Square_licenses.txt";
    CHECK(report.licenses.enabled);
    CHECK(report.licenses.written);
    CHECK(report.licenses.jsonFile == json);
    CHECK(report.licenses.items == 2);
    CHECK(report.licenses.warnings == 2);
    const nlohmann::json written = nlohmann::json::parse(readTextFile(json));
    CHECK(schemaProblem("license-report.schema.json", written) == "");
    CHECK(written["plan_fingerprint"] == "abc");
    CHECK(readTextFile(text).find("not legal advice") != std::string::npos);
    CHECK(fileProblem("export-report.schema.json", f.exportReportFile()) == "");

    options.licenses.enabled = false;
    requireOk(writeExportOptions(f.folder, options));
    const ExportReport off = runExport(f.request);
    requireOk(off.status);
    CHECK_FALSE(off.licenses.enabled);
    CHECK_FALSE(fs::exists(json));
    CHECK_FALSE(fs::exists(text));
}

TEST_CASE("without used items the license report is skipped and the export still works", "[core][native][run][export][licenses]") {
    Run f("nrun-licenses-none");
    ExportOptions options;
    options.licenses.enabled = true;
    requireOk(writeExportOptions(f.folder, options));
    fs::remove(f.folder / "build" / "used-items.json");
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    CHECK(report.licenses.enabled);
    CHECK_FALSE(report.licenses.written);
    CHECK_FALSE(report.licenses.reason.empty());
    CHECK_FALSE(fs::exists(f.exportDir() / "Square_licenses.json"));
}

TEST_CASE("an export into its own output folder leaves export alone", "[core][native][run][export]") {
    Run f("nrun-export-out");
    f.request.outputFolder = f.folder / "build" / "links" / "x" / "out";
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    CHECK_FALSE(fs::exists(f.exportDir()));
    CHECK(report.reportFile == f.request.outputFolder / "export_report.json");
    CHECK(fs::exists(f.request.outputFolder / "Square.glb"));
}

TEST_CASE("a link export whose inputs did not change keeps the files of the last one", "[core][native][run][export][reuse]") {
    Run f("nrun-reuse");
    f.request.settings.profile = ExportProfile::Unreal;
    f.request.reuse = true;
    f.request.outputFolder = f.folder / "build" / "links" / "unreal" / "out";
    const ExportReport first = runExport(f.request);
    requireOk(first.status);
    CHECK_FALSE(first.kept);
    const ExportReport second = runExport(f.request);
    requireOk(second.status);
    CHECK(second.kept);
    CHECK(second.files == first.files);
    CHECK(second.linkBundleFile == first.linkBundleFile);

    // A changed plan, or reuse off, makes it again.
    f.request.project.plan.floors[0].lights[0].z = 2.5;
    f.buildRequest.project = f.request.project;
    requireOk(runBuild(f.buildRequest).status);
    CHECK_FALSE(runExport(f.request).kept);
    CHECK(runExport(f.request).kept);
    f.request.reuse = false;
    CHECK_FALSE(runExport(f.request).kept);
}

TEST_CASE("a rebuilt glb stops a link export being kept", "[core][native][run][export][reuse]") {
    Run f("nrun-reuse-rebuild");
    f.request.settings.profile = ExportProfile::Unreal;
    f.request.reuse = true;
    f.request.outputFolder = f.folder / "build" / "links" / "unreal" / "out";
    requireOk(runExport(f.request).status);
    f.buildRequest.project.plan.floors[0].walls[0].thickness = 0.3;
    f.request.project = f.buildRequest.project;
    requireOk(runBuild(f.buildRequest).status);
    CHECK_FALSE(runExport(f.request).kept);
}

TEST_CASE("every sample project builds and exports natively", "[core][native][run][samples]") {
    for (const char* name : {"apartment", "house", "lamp-lab", "modern-villa"}) {
        INFO(name);
        TempDir tmp(std::string("nrun-sample-") + name);
        const fs::path folder = tmp.path() / "Project";
        fs::copy(fs::path(PLYNTH_SAMPLES_DIR) / "projects" / name, folder, fs::copy_options::recursive);
        const ProjectLoad load = loadProject(folder);
        requireOk(load.status);
        BuildRequest build;
        build.projectFolder = folder;
        build.project = load.project;
        const BuildReport built = runBuild(build);
        requireOk(built.status);
        CHECK(built.triangles > 0);
        // The samples hold furniture, which needs a library; with none set that is the one error a build may have.
        for (const BuildProblem& problem : built.problems) {
            if (problem.severity == BuildSeverity::Error) CHECK(problem.code == "no_library");
        }
        CHECK(fileProblem("build-report.schema.json", folder / "build" / "build.json") == "");

        ExportRequest request;
        request.projectFolder = folder;
        request.project = load.project;
        // Without a library the furniture is missing, so only that check may stand in the way.
        request.settings.force = true;
        const ExportReport exported = runExport(request);
        requireOk(exported.status);
        for (const std::string& id : exported.overridden) {
            INFO(id);
            CHECK(id == "build_complete");
        }
        CHECK(exported.exported);
        CHECK_FALSE(exported.files.empty());
        CHECK(fileProblem("export-report.schema.json", folder / "export" / "export_report.json") == "");
    }
}

TEST_CASE("the atlas, trim sheet, wear and outside only choices are applied", "[core][native][run][export]") {
    Run f("nrun-applied");
    requireOk(runExport(f.request).status);
    f.request.settings.shaping.atlas = true;
    f.request.settings.shaping.trimSheet = true;
    f.request.settings.shaping.bakeWear = true;
    f.request.settings.shaping.exteriorOnly = true;
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    CHECK(report.budget.sheets.contains("atlas"));
    CHECK(report.budget.sheets.contains("trim_sheet"));
    CHECK(report.budget.sheets.contains("bake_wear"));
    CHECK(fs::is_regular_file(report.exteriorFile));
    CHECK(fs::is_regular_file(report.exteriorData));
}

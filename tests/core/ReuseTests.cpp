#include "BuildFixtures.h"
#include "FakeBlender.h"
#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/Blender.h>
#include <plynth/core/Build.h>
#include <plynth/core/BuildPartial.h>
#include <plynth/core/Export.h>
#include <plynth/core/ProjectFiles.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// How many jobs the fake Blender in a folder has been given.
int jobsSeen(const fs::path& blenderFolder)
{
    std::ifstream in(blenderFolder / "fake_jobs.log");
    std::string line;
    int count = 0;
    while (std::getline(in, line)) {
        if (!line.empty()) ++count;
    }
    return count;
}

// The text of a report with what differs from run to run taken out: ids, times and the steps.
Json withoutTimes(Json json)
{
    for (const char* key : {"job_id", "started_at", "elapsed_ms", "steps", "kept", "reused_results"}) json.erase(key);
    return json;
}

// Replaces every copy of a text inside another text.
void replaceAll(std::string& text, const std::string& from, const std::string& to)
{
    if (from.empty()) return;
    for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) text.replace(at, from.size(), to);
}

// Every regular file under a folder, by relative name, with its content, except the named files. The test folder's own path is
// written as a mark in the content, because a fake Blender file may hold absolute paths and two runs use two folders.
std::map<std::string, std::string> contentsOf(const fs::path& folder, const fs::path& testFolder, const std::vector<std::string>& skip)
{
    std::map<std::string, std::string> out;
    std::error_code ec;
    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(folder, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::string name = pathToUtf8(fs::relative(entry.path(), folder, ec));
        for (char& c : name) {
            if (c == '\\') c = '/';
        }
        bool skipped = false;
        for (const std::string& s : skip) skipped = skipped || name == s || name.rfind(s + "/", 0) == 0;
        if (skipped) continue;
        std::string content = readTextFile(entry.path());
        const std::u8string generic = testFolder.generic_u8string();
        replaceAll(content, std::string(generic.begin(), generic.end()), "<test>");
        out[name] = std::move(content);
    }
    return out;
}

struct BuildReuseFixture {
    explicit BuildReuseFixture(const std::string& tag) : tmp(tag)
    {
        projectFolder = tmp.path() / "Project";
        fs::create_directories(projectFolder);
        blenderFolder = tmp.path() / "blender";
        const fs::path exe = makeFakeBlender(blenderFolder, "5.2.0");
        request.projectFolder = projectFolder;
        request.project = buildProject();
        request.project.plan.floors[0].items.clear();
        request.project.plan.floors.push_back(Floor{.id = "f2", .name = "Upper"});
        request.blender = inspectBlender(exe);
        request.run.scriptsFolder = makeFakeScripts(tmp.path() / "scripts");
    }

    fs::path buildFolder() const { return projectFolder / "build"; }
    int jobs() const { return jobsSeen(blenderFolder); }

    // The files of the build folder that a build leaves, without the files that hold times and ids.
    std::map<std::string, std::string> outputs() const
    {
        return contentsOf(buildFolder(), tmp.path(), {"build.json", "job.json", "result.json", "progress.json", "blender.log", "build-prints.json",
                                           "build-files.json", "cache"});
    }

    Json report() const { return withoutTimes(Json::parse(readTextFile(buildFolder() / "build.json"))); }

    TempDir tmp;
    fs::path projectFolder;
    fs::path blenderFolder;
    BuildRequest request;
};

struct ExportReuseFixture {
    explicit ExportReuseFixture(const std::string& tag) : tmp(tag)
    {
        projectFolder = tmp.path() / "Project";
        fs::create_directories(projectFolder / "build");
        std::ofstream(projectFolder / "build" / "building.blend", std::ios::binary) << "FAKEBLEND";
        blenderFolder = tmp.path() / "blender";
        const fs::path exe = makeFakeBlender(blenderFolder, "5.2.0");
        request.projectFolder = projectFolder;
        request.project = squareProjectWithWalls();
        request.project.settings.name = "Square";
        request.blender = inspectBlender(exe);
        request.run.scriptsFolder = makeFakeScripts(tmp.path() / "scripts");
    }

    fs::path exportDir() const { return projectFolder / "export"; }
    int jobs() const { return jobsSeen(blenderFolder); }

    // Everything in the export folder except the report and the prints.
    std::map<std::string, std::string> outputs() const { return contentsOf(exportDir(), tmp.path(), {"export_report.json", "export-prints.json"}); }

    Json report() const { return withoutTimes(Json::parse(readTextFile(exportDir() / "export_report.json"))); }

    TempDir tmp;
    fs::path projectFolder;
    fs::path blenderFolder;
    ExportRequest request;
};

}

TEST_CASE("an unchanged build is kept and runs no Blender", "[core][reuse][build]") {
    BuildReuseFixture f("reuse-build-kept");
    const BuildReport first = runBuild(f.request);
    requireOk(first.status);
    REQUIRE_FALSE(first.kept);
    REQUIRE(f.jobs() == 1);
    REQUIRE(readBuildFiles(f.buildFolder()));

    const BuildReport second = runBuild(f.request);
    requireOk(second.status);
    REQUIRE(second.kept);
    REQUIRE(f.jobs() == 1);
    REQUIRE(second.jobId != first.jobId);
    REQUIRE(second.blendFile == first.blendFile);
    REQUIRE(second.objects == first.objects);
    REQUIRE(second.rebuiltFloors.empty());

    const Json written = Json::parse(readTextFile(f.buildFolder() / "build.json"));
    REQUIRE(written["kept"] == true);
    REQUIRE(written["job_id"] == second.jobId);
    REQUIRE(schemaProblem("build-report.schema.json", written).empty());
    const BuildReportRead read = readBuildReport(f.projectFolder);
    requireOk(read.status);
    REQUIRE(read.report.kept);

    // The prints still belong to the build that made the files, so a later partial build starts from them.
    const auto prints = readBuildPrints(f.buildFolder());
    REQUIRE(prints);
    REQUIRE(prints->jobId == first.jobId);
}

TEST_CASE("a changed worker script stops a build being kept", "[core][reuse][build][worker]") {
    BuildReuseFixture f("reuse-build-worker");
    requireOk(runBuild(f.request).status);
    REQUIRE(f.jobs() == 1);
    const BuildReport same = runBuild(f.request);
    requireOk(same.status);
    REQUIRE(same.kept);

    std::ofstream(f.request.run.scriptsFolder / "plynth_worker.py", std::ios::trunc) << "# the worker, changed\n";
    const BuildReport changed = runBuild(f.request);
    requireOk(changed.status);
    REQUIRE_FALSE(changed.kept);
    REQUIRE(f.jobs() == 2);
}

TEST_CASE("a build with reuse off runs Blender again and is not kept", "[core][reuse][build]") {
    BuildReuseFixture f("reuse-build-off");
    requireOk(runBuild(f.request).status);
    f.request.reuse = false;
    const BuildReport again = runBuild(f.request);
    requireOk(again.status);
    REQUIRE_FALSE(again.kept);
    REQUIRE(f.jobs() == 2);
    REQUIRE_FALSE(Json::parse(readTextFile(f.buildFolder() / "build.json")).contains("kept"));
}

TEST_CASE("a build made with reuse off is kept by the next build with reuse on", "[core][reuse][build]") {
    BuildReuseFixture f("reuse-build-after-off");
    f.request.reuse = false;
    const BuildReport first = runBuild(f.request);
    requireOk(first.status);
    REQUIRE_FALSE(first.kept);
    REQUIRE(readBuildFiles(f.buildFolder()));

    f.request.reuse = true;
    const BuildReport second = runBuild(f.request);
    requireOk(second.status);
    REQUIRE(second.kept);
    REQUIRE(f.jobs() == 1);
}

TEST_CASE("the full option builds again even when nothing changed", "[core][reuse][build]") {
    BuildReuseFixture f("reuse-build-full");
    requireOk(runBuild(f.request).status);
    f.request.full = true;
    const BuildReport again = runBuild(f.request);
    requireOk(again.status);
    REQUIRE_FALSE(again.kept);
    REQUIRE(f.jobs() == 2);
}

TEST_CASE("a changed plan, a changed file or a missing file stops a build being kept", "[core][reuse][build]") {
    BuildReuseFixture f("reuse-build-changed");
    requireOk(runBuild(f.request).status);
    REQUIRE(f.jobs() == 1);

    SECTION("the plan changed") {
        f.request.project.plan.floors[0].openings[0].offset += 0.1;
        const BuildReport again = runBuild(f.request);
        requireOk(again.status);
        REQUIRE_FALSE(again.kept);
        REQUIRE(f.jobs() == 2);
    }
    SECTION("building.blend was written to") {
        std::ofstream(f.buildFolder() / "building.blend", std::ios::binary) << "SOMETHING ELSE ENTIRELY";
        const BuildReport again = runBuild(f.request);
        requireOk(again.status);
        REQUIRE_FALSE(again.kept);
        REQUIRE(f.jobs() == 2);
    }
    SECTION("a file the build listed is gone") {
        const auto record = readBuildFiles(f.buildFolder());
        REQUIRE(record);
        REQUIRE(record->files.size() >= 1);
        fs::remove(f.buildFolder() / pathFromUtf8(record->files.front().name));
        const BuildReport again = runBuild(f.request);
        requireOk(again.status);
        REQUIRE_FALSE(again.kept);
        REQUIRE(f.jobs() == 2);
    }
    SECTION("the record of the files is missing") {
        removeBuildFiles(f.buildFolder());
        const BuildReport again = runBuild(f.request);
        requireOk(again.status);
        REQUIRE_FALSE(again.kept);
        REQUIRE(f.jobs() == 2);
    }
}

TEST_CASE("a kept build gives the same output as a build made again", "[core][reuse][build]") {
    BuildReuseFixture kept("reuse-build-same-a");
    requireOk(runBuild(kept.request).status);
    requireOk(runBuild(kept.request).status);
    REQUIRE(kept.jobs() == 1);

    BuildReuseFixture scratch("reuse-build-same-b");
    scratch.request.reuse = false;
    requireOk(runBuild(scratch.request).status);
    requireOk(runBuild(scratch.request).status);
    REQUIRE(scratch.jobs() == 2);

    // The two project folders have different names, so the paths in the reports are compared by file name.
    const auto strip = [](Json report) {
        report.erase("outputs");
        return report;
    };
    REQUIRE(strip(kept.report()) == strip(scratch.report()));
    REQUIRE(kept.outputs() == scratch.outputs());
}

TEST_CASE("a build with no furniture or assets gets no cache part in its job", "[core][reuse][build]") {
    BuildReuseFixture f("reuse-build-cache-param");
    requireOk(runBuild(f.request).status);
    const Json job = Json::parse(readTextFile(f.buildFolder() / "job.json"));
    REQUIRE_FALSE(job["params"].contains("cache"));
    f.request.reuse = false;
    requireOk(runBuild(f.request).status);
    REQUIRE_FALSE(Json::parse(readTextFile(f.buildFolder() / "job.json"))["params"].contains("cache"));
}

TEST_CASE("an unchanged export is kept and runs no Blender", "[core][reuse][export]") {
    ExportReuseFixture f("reuse-export-kept");
    const ExportReport first = runExport(f.request);
    requireOk(first.status);
    REQUIRE_FALSE(first.kept);
    REQUIRE(f.jobs() == 1);
    REQUIRE(readExportPrints(f.exportDir()));

    const ExportReport second = runExport(f.request);
    requireOk(second.status);
    REQUIRE(second.kept);
    REQUIRE(second.exported);
    REQUIRE(f.jobs() == 1);
    REQUIRE(second.files == first.files);
    REQUIRE(second.textureCount == first.textureCount);
    REQUIRE(second.objects == first.objects);
    REQUIRE(second.triangles == first.triangles);
    REQUIRE(second.checks.size() == first.checks.size());

    const Json written = Json::parse(readTextFile(f.exportDir() / "export_report.json"));
    REQUIRE(written["kept"] == true);
    REQUIRE(written["job_id"] == second.jobId);
}

TEST_CASE("a changed worker script stops an export being kept", "[core][reuse][export][worker]") {
    ExportReuseFixture f("reuse-export-worker");
    requireOk(runExport(f.request).status);
    REQUIRE(f.jobs() == 1);
    const ExportReport same = runExport(f.request);
    requireOk(same.status);
    REQUIRE(same.kept);

    std::ofstream(f.request.run.scriptsFolder / "plynth_worker.py", std::ios::trunc) << "# the worker, changed\n";
    const ExportReport changed = runExport(f.request);
    requireOk(changed.status);
    REQUIRE_FALSE(changed.kept);
    REQUIRE(f.jobs() == 2);
}

TEST_CASE("an export with reuse off, a changed project or a changed file runs Blender again", "[core][reuse][export]") {
    ExportReuseFixture f("reuse-export-changed");
    requireOk(runExport(f.request).status);
    REQUIRE(f.jobs() == 1);

    SECTION("reuse off") {
        f.request.reuse = false;
        const ExportReport again = runExport(f.request);
        requireOk(again.status);
        REQUIRE_FALSE(again.kept);
        REQUIRE(f.jobs() == 2);
    }
    SECTION("another name") {
        f.request.project.settings.name = "Other";
        const ExportReport again = runExport(f.request);
        requireOk(again.status);
        REQUIRE_FALSE(again.kept);
        REQUIRE(f.jobs() == 2);
    }
    SECTION("building.blend has other content") {
        std::ofstream(f.projectFolder / "build" / "building.blend", std::ios::binary) << "FAKEBLEND2";
        const ExportReport again = runExport(f.request);
        requireOk(again.status);
        REQUIRE_FALSE(again.kept);
        REQUIRE(f.jobs() == 2);
    }
    SECTION("an exported file was changed") {
        std::ofstream(f.exportDir() / "Square.fbx", std::ios::binary) << "STALE";
        const ExportReport again = runExport(f.request);
        requireOk(again.status);
        REQUIRE_FALSE(again.kept);
        REQUIRE(f.jobs() == 2);
        REQUIRE(readTextFile(f.exportDir() / "Square.fbx") == "FAKEFBX");
    }
    SECTION("an exported texture is gone") {
        fs::remove_all(f.exportDir() / "Textures");
        const ExportReport again = runExport(f.request);
        requireOk(again.status);
        REQUIRE_FALSE(again.kept);
        REQUIRE(fs::is_regular_file(f.exportDir() / "Textures" / "T_Fake_BaseColor.png"));
    }
}

TEST_CASE("a building.blend that was only touched keeps the export", "[core][reuse][export]") {
    ExportReuseFixture f("reuse-export-touched");
    requireOk(runExport(f.request).status);
    fs::last_write_time(f.projectFolder / "build" / "building.blend", fs::file_time_type::clock::now() + std::chrono::hours(1));
    const ExportReport again = runExport(f.request);
    requireOk(again.status);
    REQUIRE(again.kept);
    REQUIRE(f.jobs() == 1);
}

TEST_CASE("a kept export gives the same output as an export made again", "[core][reuse][export]") {
    ExportReuseFixture kept("reuse-export-same-a");
    requireOk(runExport(kept.request).status);
    requireOk(runExport(kept.request).status);
    REQUIRE(kept.jobs() == 1);

    ExportReuseFixture scratch("reuse-export-same-b");
    scratch.request.reuse = false;
    requireOk(runExport(scratch.request).status);
    requireOk(runExport(scratch.request).status);
    REQUIRE(scratch.jobs() == 2);

    const auto strip = [](Json report) {
        report.erase("log_file");
        report.erase("report_file");
        report.erase("materials_file");
        report.erase("outputs");
        return report;
    };
    REQUIRE(strip(kept.report()) == strip(scratch.report()));
    REQUIRE(kept.outputs() == scratch.outputs());
}

TEST_CASE("a check only export is never kept and leaves the prints alone", "[core][reuse][export]") {
    ExportReuseFixture f("reuse-export-check");
    requireOk(runExport(f.request).status);
    f.request.settings.write = false;
    const ExportReport check = runExport(f.request);
    requireOk(check.status);
    REQUIRE_FALSE(check.kept);
    REQUIRE(f.jobs() == 2);
}

TEST_CASE("file stamps hold until a file changes", "[core][reuse]") {
    TempDir tmp("reuse-stamps");
    fs::create_directories(tmp.path() / "sub");
    std::ofstream(tmp.path() / "a.txt") << "one";
    std::ofstream(tmp.path() / "sub" / "b.txt") << "two";
    const std::vector<FileStamp> stamps = stampFiles(tmp.path(), {"a.txt", "missing.txt"}, {"sub", "nofolder"});
    REQUIRE(stamps.size() == 2);
    REQUIRE(stamps[0].name == "a.txt");
    REQUIRE(stamps[1].name == "sub/b.txt");
    REQUIRE(stampsHold(tmp.path(), stamps));
    REQUIRE_FALSE(stampsHold(tmp.path(), {}));
    std::ofstream(tmp.path() / "a.txt") << "longer";
    REQUIRE_FALSE(stampsHold(tmp.path(), stamps));
}

TEST_CASE("a file a send rewrites keeps the export when its stamp is refreshed", "[core][reuse][export]") {
    TempDir tmp("reuse-refresh");
    std::ofstream(tmp.path() / "Square_materials.json") << "one";
    std::ofstream(tmp.path() / "Square.fbx") << "fbx";
    ExportPrints prints;
    prints.job = "0123456789abcdef";
    prints.files = stampFiles(tmp.path(), {"Square_materials.json", "Square.fbx"}, {});
    REQUIRE(writeExportPrints(tmp.path(), prints));

    std::ofstream(tmp.path() / "Square_materials.json") << "longer, with references";
    REQUIRE_FALSE(stampsHold(tmp.path(), readExportPrints(tmp.path())->files));
    REQUIRE(refreshExportPrintFile(tmp.path(), "Square_materials.json"));
    REQUIRE(stampsHold(tmp.path(), readExportPrints(tmp.path())->files));
    REQUIRE(readExportPrints(tmp.path())->job == prints.job);

    std::ofstream(tmp.path() / "Square_library.json") << "manifest of the last send";
    const ExportPrints now = exportPrintsNow("0123456789abcdef", tmp.path() / "missing.blend", tmp.path());
    REQUIRE(now.files.size() == 2);
    for (const FileStamp& stamp : now.files) REQUIRE(stamp.name != "Square_library.json");

    REQUIRE_FALSE(refreshExportPrintFile(tmp.path(), "Other.json"));
    std::ofstream(tmp.path() / "Square.fbx") << "changed fbx";
    REQUIRE_FALSE(stampsHold(tmp.path(), readExportPrints(tmp.path())->files));
}

TEST_CASE("the content print follows the content", "[core][reuse]") {
    TempDir tmp("reuse-content");
    std::ofstream(tmp.path() / "a.bin", std::ios::binary) << "0123456789abcdefXYZ";
    std::ofstream(tmp.path() / "b.bin", std::ios::binary) << "0123456789abcdefXYZ";
    std::ofstream(tmp.path() / "c.bin", std::ios::binary) << "0123456789abcdefXYY";
    const std::string a = fileContentPrint(tmp.path() / "a.bin");
    REQUIRE(a.size() == 16);
    REQUIRE(a == fileContentPrint(tmp.path() / "b.bin"));
    REQUIRE(a != fileContentPrint(tmp.path() / "c.bin"));
    REQUIRE(fileContentPrint(tmp.path() / "none.bin").empty());
}

TEST_CASE("the export job print ignores the ids and follows the rest", "[core][reuse]") {
    Json job = Json::object();
    job["job_id"] = "export-1";
    job["result_file"] = "D:/one/result.json";
    job["params"] = Json{{"a", 1}};
    const Json extra = Json{{"gameplay", false}};
    const std::string base = exportJobPrint(job, extra);
    job["job_id"] = "export-2";
    job["result_file"] = "D:/two/result.json";
    REQUIRE(exportJobPrint(job, extra) == base);
    job["params"]["a"] = 2;
    REQUIRE(exportJobPrint(job, extra) != base);
    job["params"]["a"] = 1;
    REQUIRE(exportJobPrint(job, Json{{"gameplay", true}}) != base);
}

TEST_CASE("the inputs print follows the files a job names", "[core][reuse]") {
    TempDir tmp("reuse-inputs");
    fs::create_directories(tmp.path() / "asset");
    std::ofstream(tmp.path() / "asset" / "asset.blend") << "BLEND";
    std::ofstream(tmp.path() / "asset" / "map.png") << "PNG";
    const Json params = Json{{"assets", Json::array({Json{{"blend_file", pathToUtf8(tmp.path() / "asset" / "asset.blend")}}})}};
    const std::string before = jobInputsPrint(params);
    REQUIRE(jobInputsPrint(params) == before);
    std::ofstream(tmp.path() / "asset" / "map.png") << "A LARGER PNG";
    REQUIRE(jobInputsPrint(params) != before);
}

TEST_CASE("the files record and the export prints are written and read back", "[core][reuse]") {
    TempDir tmp("reuse-records");
    BuildFilesRecord record;
    record.jobId = "build-1";
    record.inputs = "abc";
    record.files = {{"building.blend", 9, 123}, {"textures/x.png", 3, 456}};
    REQUIRE(writeBuildFiles(tmp.path(), record));
    const auto read = readBuildFiles(tmp.path());
    REQUIRE(read);
    REQUIRE(read->jobId == "build-1");
    REQUIRE(read->inputs == "abc");
    REQUIRE(read->files == record.files);
    removeBuildFiles(tmp.path());
    REQUIRE_FALSE(readBuildFiles(tmp.path()));

    ExportPrints prints;
    prints.job = "0123456789abcdef";
    prints.blendSize = 9;
    prints.blendTime = 77;
    prints.blendHash = "fedcba9876543210";
    prints.files = {{"Square.fbx", 7, 5}};
    REQUIRE(writeExportPrints(tmp.path(), prints));
    const auto back = readExportPrints(tmp.path());
    REQUIRE(back);
    REQUIRE(back->job == prints.job);
    REQUIRE(back->blendSize == 9);
    REQUIRE(back->blendHash == prints.blendHash);
    REQUIRE(back->files == prints.files);
    removeExportPrints(tmp.path());
    REQUIRE_FALSE(readExportPrints(tmp.path()));
}

TEST_CASE("records left by 0.4.4 are not read, so its builds and exports are made again", "[core][reuse]") {
    REQUIRE(kKeptVersion == 3);
    REQUIRE(kBuildPrintsVersion == 3);
    TempDir tmp("reuse-old-records");
    std::ofstream(tmp.path() / "build-files.json")
        << R"({"format":"plynth-build-files","version":1,"job_id":"b","inputs":"x","files":[{"name":"building.blend","size":1,"time":2}]})";
    REQUIRE_FALSE(readBuildFiles(tmp.path()));
    std::ofstream(tmp.path() / "export-prints.json")
        << R"({"format":"plynth-export-prints","version":1,"job":"j","blend":{"size":1,"time":2,"hash":"h"},"files":[]})";
    REQUIRE_FALSE(readExportPrints(tmp.path()));
    std::ofstream(tmp.path() / "build-prints.json")
        << R"({"format":"plynth-build-prints","version":1,"job_id":"a","blender_version":"","shared":"x","floors":[]})";
    REQUIRE_FALSE(readBuildPrints(tmp.path()));
}

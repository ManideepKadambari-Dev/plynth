#include "FakeBlender.h"
#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/Export.h>
#include <plynth/core/ExportBudgetReport.h>
#include <plynth/core/ExportJob.h>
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

// A built project folder, a fake Blender in the given mode and a request to export it.
struct WeightFixture {
    WeightFixture(const std::string& tag, const std::string& mode) : tmp(tag)
    {
        projectFolder = tmp.path() / "Project";
        fs::create_directories(projectFolder / "build");
        std::ofstream(projectFolder / "build" / "building.blend", std::ios::binary) << "FAKEBLEND";
        const fs::path exe = makeFakeBlender(tmp.path() / "blender", "5.2.0", mode);
        request.projectFolder = projectFolder;
        request.reuse = false;
        request.project = squareProjectWithWalls();
        request.project.settings.name = "Square";
        request.blender = inspectBlender(exe);
        request.run.scriptsFolder = makeFakeScripts(tmp.path() / "scripts");
    }

    fs::path exportDir() const { return projectFolder / "export"; }

    TempDir tmp;
    fs::path projectFolder;
    ExportRequest request;
};

// Adds up the sizes of every file below a folder, leaving out the report and the reuse prints.
long long folderBytes(const fs::path& folder)
{
    long long total = 0;
    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(folder)) {
        const std::string name = entry.path().filename().string();
        if (!entry.is_regular_file() || name == "export_report.json" || name == "export-prints.json") continue;
        total += static_cast<long long>(entry.file_size());
    }
    return total;
}

// The valid export result of the test data with the given output keys added.
Json resultWith(const Json& extra)
{
    Json result = Json::parse(readTextFile(fs::path(PLYNTH_TEST_DATA_DIR) / "export" / "result-valid.json"));
    for (const auto& [key, value] : extra.items()) result["output"][key] = value;
    return result;
}
}

TEST_CASE("the export report carries the weight with the bytes of every file it wrote", "[core][exportweight][export]")
{
    WeightFixture f("weight-run", "weight");
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    REQUIRE(report.weight);
    CHECK(report.weight->before.meshes == 14);
    CHECK(report.weight->after.meshes == 10);
    CHECK(report.weight->cuts.sharedMeshes == 4);
    CHECK(report.weight->fileBytes == folderBytes(f.exportDir()));
    CHECK(report.weight->fileBytes > 0);

    const nlohmann::json written = nlohmann::json::parse(readTextFile(f.exportDir() / "export_report.json"));
    CHECK(written["weight"]["before"]["slots"] == 30);
    CHECK(written["weight"]["file_bytes"] == report.weight->fileBytes);
    CHECK(schemaProblem("export-report.schema.json", written).empty());
    const ExportReportRead back = readExportReport(f.projectFolder);
    requireOk(back.status);
    CHECK(back.report.weight == report.weight);

    // The one colour picture becomes a value in the materials file is checked in ExportMaterialsTests; here the
    // names and values reach core from the result.
    const nlohmann::json result = nlohmann::json::parse(readTextFile(f.projectFolder / "build" / "export_work" / "result.json"));
    CHECK(result["output"]["texture_values"]["T_Fake_BaseColor.png"].size() == 3);
}

TEST_CASE("an export without a weight in its result has none in the report", "[core][exportweight][export]")
{
    WeightFixture f("weight-none", "");
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    CHECK_FALSE(report.weight);
    const nlohmann::json written = nlohmann::json::parse(readTextFile(f.exportDir() / "export_report.json"));
    CHECK_FALSE(written.contains("weight"));
}

TEST_CASE("the result's texture names and values are read and checked", "[core][exportweight]")
{
    const Json good = resultWith(Json{{"texture_names", Json{{"Oak_Roughness", "Oak_Normal.png"}}},
                                      {"texture_values", Json{{"Glass_Opacity.png", Json::array({0.25, 0.25, 0.25})}}}});
    const ExportWorkerOutput out = readExportResult(good, "export-00000001");
    requireOk(out.header.status);
    CHECK(out.textureNames.at("Oak_Roughness") == "Oak_Normal.png");
    CHECK(out.textureValues.at("Glass_Opacity.png") == std::vector<double>{0.25, 0.25, 0.25});

    const Json outOfRange = resultWith(Json{{"texture_values", Json{{"A.png", Json::array({1.5, 0.0, 0.0})}}}});
    CHECK(readExportResult(outOfRange, "export-00000001").header.status.code == ErrorCode::BadFile);
    const Json folder = resultWith(Json{{"texture_names", Json{{"A", "sub/A.png"}}}});
    CHECK(readExportResult(folder, "export-00000001").header.status.code == ErrorCode::BadFile);
}

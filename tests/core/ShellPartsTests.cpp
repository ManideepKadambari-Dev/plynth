#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/EngineLink.h>
#include <plynth/core/Export.h>
#include <plynth/core/ExportJob.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/UnrealLink.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <string>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// The valid export result of the export tests, with a parts file and a parts mesh file added.
nlohmann::json partsResult()
{
    nlohmann::json result = nlohmann::json::parse(readTextFile(fs::path(PLYNTH_TEST_DATA_DIR) / "export" / "result-valid.json"));
    result["output"]["files"].push_back(
        nlohmann::json{{"group", "building"}, {"file", "Flat_Parts.fbx"}, {"objects", 2}, {"triangles", 50}, {"role", "parts"}});
    result["output"]["parts"] = nlohmann::json::parse(
        R"({"file": "Flat_parts.json", "placements": 3,
            "assets": [{"asset": "armchair", "variant": "", "hidden_parts": ["cushion"], "materials": {"Fabric": "red_fabric"}},
                       {"asset": "lamp", "variant": "tall", "hidden_parts": [], "materials": {}}]})");
    return result;
}

}

TEST_CASE("the send part names read back", "[core][shellparts]")
{
    for (const char* name : {"all", "shell", "parts"}) {
        const std::optional<EngineSendPart> part = engineSendPartFromName(name);
        REQUIRE(part);
        CHECK(engineSendPartName(*part) == name);
    }
    CHECK_FALSE(engineSendPartFromName("furniture"));
    CHECK_FALSE(engineSendPartFromName(""));
}



TEST_CASE("the export report keeps the parts file, its assets and the role of a file", "[core][shellparts]")
{
    TempDir tmp("shell-parts-report");
    ExportReport report;
    report.exported = true;
    report.reportFile = tmp.path() / "export_report.json";
    report.partsData = tmp.path() / "Flat_parts.json";
    report.partsPlacements = 3;
    report.partsAssets = {{"armchair", "", {"cushion"}, {{"Fabric", "red_fabric"}}}, {"lamp", "tall", {}, {}}};
    ExportFileOutput parts;
    parts.group = "building";
    parts.file = "Flat_Parts.fbx";
    parts.role = "parts";
    report.fileOutputs.push_back(parts);
    report.files.push_back(tmp.path() / "Flat_Parts.fbx");

    const nlohmann::json json = nlohmann::json::parse(exportReportToJson(report).dump());
    CHECK(json["outputs"]["files"][0]["role"] == "parts");
    CHECK(json["parts"]["placements"] == 3);
    CHECK(json["parts"]["assets"].size() == 2);

    const ExportReport plain{};
    CHECK_FALSE(exportReportToJson(plain).contains("parts"));
}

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

TEST_CASE("the export result reads the parts file and the role of a parts mesh file", "[core][shellparts]")
{
    const ExportWorkerOutput out = readExportResult(partsResult(), "export-00000001");
    requireOk(out.header.status);
    REQUIRE(out.files.size() == 2);
    CHECK(out.files[0].role.empty());
    CHECK(out.files[1].role == "parts");
    REQUIRE(out.parts);
    CHECK(out.parts->file == "Flat_parts.json");
    CHECK(out.parts->placements == 3);
    REQUIRE(out.parts->assets.size() == 2);
    CHECK(out.parts->assets[0].asset == "armchair");
    CHECK(out.parts->assets[0].hiddenParts == std::vector<std::string>{"cushion"});
    CHECK(out.parts->assets[0].materials.at("Fabric") == "red_fabric");
    CHECK(out.parts->assets[1].variant == "tall");
}

TEST_CASE("an export result without parts has none", "[core][shellparts]")
{
    nlohmann::json result = partsResult();
    result["output"].erase("parts");
    result["output"]["files"].erase(1);
    const ExportWorkerOutput out = readExportResult(result, "export-00000001");
    requireOk(out.header.status);
    CHECK_FALSE(out.parts);
    CHECK(out.files[0].role.empty());

    result["output"]["files"][0]["role"] = "shell";
    CHECK_FALSE(readExportResult(result, "export-00000001").header.status.ok());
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

TEST_CASE("the Unreal job lists the parts file and the Plynth made parts meshes apart from the shell", "[core][link][shellparts]")
{
    TempDir tmp("shell-parts-job");
    const fs::path out = linkFolder(tmp.path() / "My Flat", kUnrealLinkId) / "out";
    fs::create_directories(out);
    for (const char* name : {"My_Flat.fbx", "My_Flat_Parts.fbx", "My_Flat_parts.json"}) std::ofstream(out / name) << "X";

    ExportReport exported;
    exported.profile = ExportProfile::Unreal;
    exported.exported = true;
    exported.fileOutputs.push_back({"building", "My_Flat.fbx", 4, 40, "My Flat"});
    ExportFileOutput parts;
    parts.group = "building";
    parts.file = "My_Flat_Parts.fbx";
    parts.objects = 2;
    parts.triangles = 10;
    parts.role = "parts";
    ExportMeshOutput mesh;
    mesh.name = "SM_My_Flat_Parts_f1";
    mesh.slotCount = 2;
    mesh.triangles = 10;
    parts.meshes.push_back(mesh);
    exported.fileOutputs.push_back(parts);
    exported.partsData = out / "My_Flat_parts.json";
    exported.partsPlacements = 2;

    EngineDelivery delivery;
    delivery.projectFolder = tmp.path() / "My Flat";
    delivery.project = squareProjectWithWalls();
    delivery.project.settings.name = "My Flat";
    delivery.editor.id = "node-1";
    delivery.editor.target = {"MyGame", "D:/Games/MyGame/", "5.8.0"};
    delivery.exported = &exported;
    delivery.workFolder = linkFolder(delivery.projectFolder, kUnrealLinkId);
    delivery.jobId = "link-3f9a07c1";
    delivery.part = EngineSendPart::Parts;
    delivery.send = sendSetOfPart(EngineSendPart::Parts);

    const nlohmann::json job = nlohmann::json::parse(makeUnrealJob(delivery, {}, delivery.workFolder / "unreal_result.json").dump());
    INFO(schemaProblem("unreal-job.schema.json", job));
    CHECK(schemaProblem("unreal-job.schema.json", job).empty());
    CHECK(job["send"] == nlohmann::json{{"shell", false}, {"openings", true}, {"props", true}});
    REQUIRE(job["meshes"].size() == 1);
    CHECK(job["meshes"][0]["file"] == "My_Flat.fbx");
    REQUIRE(job["parts"].is_object());
    CHECK(job["parts"]["placements_file"] == "My_Flat_parts.json");
    REQUIRE(job["parts"]["meshes"].size() == 1);
    CHECK(job["parts"]["meshes"][0]["file"] == "My_Flat_Parts.fbx");
    CHECK(job["parts"]["meshes"][0]["actor"] == "My_Flat_Parts");
    CHECK(job["parts"]["meshes"][0]["assets"][0]["asset"] == "SM_My_Flat_Parts_f1");

    exported.partsData.clear();
    const nlohmann::json none = nlohmann::json::parse(makeUnrealJob(delivery, {}, delivery.workFolder / "unreal_result.json").dump());
    CHECK(none["parts"].is_null());
}

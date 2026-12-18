#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/Build.h>
#include <plynth/core/CrashReport.h>
#include <plynth/core/EngineLibrary.h>
#include <plynth/core/EngineLink.h>
#include <plynth/core/Export.h>
#include <plynth/core/ExportBudgetReport.h>
#include <plynth/core/ExportFormat.h>
#include <plynth/core/ExportGroups.h>
#include <plynth/core/ExportJob.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/Settings.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// The path of an export test data file.
fs::path exportData(const std::string& name)
{
    return fs::path(PLYNTH_TEST_DATA_DIR) / "export" / name;
}

// Ordered JSON as the plain JSON the schema checker takes.
nlohmann::json loose(const Json& json)
{
    return nlohmann::json::parse(json.dump());
}

// Writes text into a file, making its folder.
void writeText(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary);
    out << text;
}

// A weight with a different number in every field, so a key read into the wrong field shows.
ExportWeight sampleWeight()
{
    ExportWeight w;
    w.before = {10, 20, 3000, 40, 12, 5000000, 9000000};
    w.after = {6, 20, 1800, 31, 8, 2100000, 4000000};
    w.cuts.sharedMeshes = 4;
    w.cuts.mergedSlots = 9;
    w.cuts.constantTextures = 2;
    w.cuts.greyTextures = 1;
    w.cuts.opaqueAlphaDropped = 3;
    w.cuts.duplicateTextures = 5;
    w.cuts.duplicateFaces = 77;
    w.cuts.unusedUvLayers = 6;
    w.cuts.unusedColourLayers = 7;
    w.cuts.packedOrm = 8;
    w.fileBytes = 123456;
    return w;
}

// A format that only exists to test the registry.
class OtherFormat final : public ExportFormat {
public:
    std::string_view id() const override { return "fbx"; }
    std::string_view name() const override { return "Other"; }
    std::string_view extension() const override { return ".other"; }
    std::string_view description() const override { return "Another format with a taken id."; }
    bool alwaysEmbeds() const override { return false; }
    bool canEmbed() const override { return false; }
    std::vector<std::string> readerNotes(bool) const override { return {}; }
};

}

TEST_CASE("the FBX and GLB formats are registered and a taken id is refused", "[core][contract050]") {
    const ExportFormat* fbx = findExportFormat(kFbxFormatId);
    const ExportFormat* glb = findExportFormat(kGlbFormatId);
    REQUIRE(fbx != nullptr);
    REQUIRE(glb != nullptr);
    CHECK(fbx->extension() == ".fbx");
    CHECK(glb->extension() == ".glb");
    CHECK_FALSE(fbx->alwaysEmbeds());
    CHECK(fbx->canEmbed());
    CHECK(glb->alwaysEmbeds());
    CHECK_FALSE(fbx->readerNotes(false).empty());
    CHECK_FALSE(glb->readerNotes(true).empty());
    CHECK(findExportFormat("obj") == nullptr);

    const std::vector<const ExportFormat*> all = allExportFormats();
    REQUIRE(all.size() >= 2);
    for (std::size_t i = 1; i < all.size(); ++i) CHECK(all[i - 1]->id() < all[i]->id());

    CHECK_FALSE(registerExportFormat(std::make_unique<OtherFormat>()));
    CHECK(findExportFormat(kFbxFormatId)->name() == "FBX");

    CHECK(exportFileInFormat("Flat.fbx", *glb) == "Flat.glb");
    CHECK(exportFileInFormat("Flat.fbx", *fbx) == "Flat.fbx");
    CHECK(exportFileInFormat("My_Flat_Walls.fbx", *glb) == "My_Flat_Walls.glb");
    CHECK(exportFileInFormat("Flat", *glb) == "Flat.glb");
}

TEST_CASE("an export weight round trips and a bad field is a bad file", "[core][contract050]") {
    const ExportWeight weight = sampleWeight();
    const Json json = exportWeightToJson(weight);
    CHECK(json["before"]["stored_triangles"] == 3000);
    CHECK(json["after"]["texture_memory"] == 4000000);
    CHECK(json["cuts"]["unused_colour_layers"] == 7);
    CHECK(json["file_bytes"] == 123456);

    Status status;
    const std::optional<ExportWeight> back = exportWeightFromJson(json, status);
    requireOk(status);
    REQUIRE(back);
    CHECK(*back == weight);

    // The worker leaves file_bytes out, and a cut it does not count reads as 0.
    Json fromWorker = json;
    fromWorker.erase("file_bytes");
    fromWorker["cuts"].erase("packed_orm");
    const std::optional<ExportWeight> worker = exportWeightFromJson(fromWorker, status);
    requireOk(status);
    REQUIRE(worker);
    CHECK(worker->fileBytes == 0);
    CHECK(worker->cuts.packedOrm == 0);
    CHECK(worker->after == weight.after);

    CHECK_FALSE(exportWeightFromJson(Json(nullptr), status));
    requireOk(status);

    Json broken = json;
    broken["after"]["slots"] = -1;
    CHECK_FALSE(exportWeightFromJson(broken, status));
    CHECK(status.code == ErrorCode::BadFile);
    CHECK(status.where == "/after/slots");
    broken = json;
    broken.erase("before");
    CHECK_FALSE(exportWeightFromJson(broken, status));
    CHECK(status.where == "/before");
}

TEST_CASE("the plain export options round trip in a version 5 or newer file and a version 4 file reads with the defaults", "[core][contract050][exportoptions]") {
    CHECK(kExportOptionsVersion == 7);
    ExportOptions options;
    CHECK_FALSE(exportOptionsToJson(options).contains("plain"));

    options.plain.format = "glb";
    Json json = exportOptionsToJson(options);
    CHECK(json["plain"] == Json{{"format", "glb"}});
    CHECK(schemaProblem("export-options.schema.json", loose(json)).empty());
    CHECK(exportOptionsFromJson(json).options == options);

    options.plain = {};
    options.plain.embedTextures = true;
    json = exportOptionsToJson(options);
    CHECK(json["plain"] == Json{{"embed_textures", true}});
    CHECK(schemaProblem("export-options.schema.json", loose(json)).empty());
    CHECK(exportOptionsFromJson(json).options == options);

    options.plain = {};
    options.plain.lods = false;
    json = exportOptionsToJson(options);
    CHECK(json["plain"] == Json{{"lods", false}});
    CHECK(json["version"] == kExportOptionsVersion);
    CHECK(schemaProblem("export-options.schema.json", loose(json)).empty());
    CHECK(exportOptionsFromJson(json).options == options);
    CHECK(PlainExportOptions{}.lods);
    CHECK_FALSE(exportOptionsToJson(ExportOptions{}).contains("plain"));

    const TempDir dir("contract050-options");
    writeText(dir.path() / "export-options.json", readTextFile(exportData("options_version_4.json")));
    const ExportOptionsRead old = readExportOptions(dir.path());
    requireOk(old.status);
    CHECK(old.options.plain == PlainExportOptions{});
    CHECK(exportOptionsToJson(old.options)["version"] == kExportOptionsVersion);

    CHECK(exportOptionsFromJson(Json::parse(R"({"format": "plynth-export-options", "version": 4, "plain": {"format": "glb"}})"))
              .status.code == ErrorCode::BadFile);
    CHECK(exportOptionsFromJson(Json::parse(R"({"format": "plynth-export-options", "version": 5, "plain": {"format": "GLB"}})"))
              .status.where == "/plain/format");
    CHECK(exportOptionsFromJson(Json::parse(R"({"format": "plynth-export-options", "version": 5, "plain": {"speed": 1}})"))
              .status.code == ErrorCode::BadFile);
}

TEST_CASE("the export job carries the format, the embedded textures and the cut switches only when set", "[core][contract050][export]") {
    TempDir tmp("contract050-job");
    ExportGroup group;
    group.id = "building";
    group.file = "Untitled.fbx";
    const Json plainJob = makeExportJob(makeNewProject(), {group}, {}, ExportBuildState{}, ExportSettings{}, tmp.path(),
                                        tmp.path() / "s", "export-00000005", tmp.path() / "result.json");
    CHECK_FALSE(plainJob["params"].contains("format"));
    CHECK_FALSE(plainJob["params"].contains("embed_textures"));
    CHECK_FALSE(plainJob["params"].contains("lod_groups"));
    CHECK_FALSE(plainJob["params"]["shaping"].contains("lighten"));
    CHECK_FALSE(plainJob["params"]["shaping"].contains("share_repeats"));

    ExportSettings settings;
    settings.format = "glb";
    settings.embedTextures = true;
    settings.lodGroups = true;
    settings.shaping.lighten = false;
    settings.shaping.shareRepeats = false;
    group.file = "Untitled.glb";
    const Json job = makeExportJob(makeNewProject(), {group}, {}, ExportBuildState{}, settings, tmp.path(), tmp.path() / "s",
                                   "export-00000006", tmp.path() / "result.json");
    CHECK(job["params"]["format"] == "glb");
    CHECK(job["params"]["embed_textures"] == true);
    CHECK(job["params"]["lod_groups"] == true);
    CHECK(job["params"]["shaping"]["lighten"] == false);
    CHECK(job["params"]["shaping"]["share_repeats"] == false);
    INFO(schemaProblem("blender-job.schema.json", loose(job)));
    CHECK(schemaProblem("blender-job.schema.json", loose(job)).empty());
}

TEST_CASE("a check that broke has the status error, reads from a result and counts apart", "[core][contract050][export]") {
    CHECK(qualityStatusName(QualityStatus::Error) == "error");
    CHECK(qualityStatusFromName("error") == QualityStatus::Error);

    Json result = Json::parse(readTextFile(exportData("result-valid.json")));
    result["output"]["checks"][2]["status"] = "error";
    result["output"]["weight"] = exportWeightToJson(sampleWeight());
    result["output"]["weight"].erase("file_bytes");
    INFO(schemaProblem("blender-result.schema.json", loose(result)));
    CHECK(schemaProblem("blender-result.schema.json", loose(result)).empty());
    const ExportWorkerOutput out = readExportResult(result, "export-00000001");
    requireOk(out.header.status);
    CHECK(out.checks[2].status == QualityStatus::Error);
    REQUIRE(out.weight);
    CHECK(out.weight->after == sampleWeight().after);
    CHECK(out.weight->fileBytes == 0);

    ExportReport report;
    report.checks = out.checks;
    CHECK(report.errorCount() == 1);
    CHECK(report.failCount() == 1);
    CHECK(report.warningCount() == 0);
}

TEST_CASE("the export report writes the file format, embedded textures, notes and weight only when set", "[core][contract050][export]") {
    TempDir tmp("contract050-report");
    ExportReport report;
    report.jobId = "export-3f9a07c1";
    report.exporter = "single";
    report.planFingerprint = "0123456789abcdef";
    report.reportFile = tmp.path() / "export" / "export_report.json";

    const Json plainJson = exportReportToJson(report);
    CHECK(plainJson["format"] == "plynth-export-report");
    CHECK_FALSE(plainJson.contains("file_format"));
    CHECK_FALSE(plainJson.contains("embedded"));
    CHECK_FALSE(plainJson.contains("format_notes"));
    CHECK_FALSE(plainJson.contains("weight"));
    CHECK_FALSE(plainJson["quality"].contains("error_count"));

    report.format = "glb";
    report.embedded = true;
    report.formatNotes = {"The textures are inside each GLB file."};
    report.weight = sampleWeight();
    report.checks.push_back(QualityCheckResult{"uvs", "UVs", QualityPhase::Scene, QualityStatus::Error, "The check uvs broke. See the log.", {}});
    const Json json = exportReportToJson(report);
    CHECK(json["file_format"] == "glb");
    CHECK(json["embedded"] == true);
    CHECK(json["format_notes"].size() == 1);
    CHECK(json["weight"]["file_bytes"] == 123456);
    CHECK(json["quality"]["error_count"] == 1);
    CHECK(json["quality"]["passed"] == true);
    INFO(schemaProblem("export-report.schema.json", loose(json)));
    CHECK(schemaProblem("export-report.schema.json", loose(json)).empty());

    writeText(report.reportFile, json.dump(2));
    const ExportReportRead read = readExportReport(tmp.path());
    requireOk(read.status);
    CHECK(read.report.format == "glb");
    CHECK(read.report.embedded);
    CHECK(read.report.formatNotes == report.formatNotes);
    CHECK(read.report.weight == report.weight);
    CHECK(read.report.errorCount() == 1);
}

TEST_CASE("a built material keeps its glass mark", "[core][contract050][export]") {
    TempDir tmp("contract050-glass");
    Json file = Json::parse(readTextFile(exportData("materials.json")));
    file["materials"][1]["glass"] = true;
    CHECK(schemaProblem("build-materials.schema.json", loose(file)).empty());
    writeText(tmp.path() / "build" / "materials.json", file.dump(2));
    const BuiltMaterialsRead read = readBuiltMaterials(tmp.path());
    requireOk(read.status);
    CHECK_FALSE(read.materials[0].glass);
    CHECK(read.materials[1].glass);

    ExportGroup group;
    group.id = "building";
    group.file = "Untitled.fbx";
    const Json job = makeExportJob(makeNewProject(), {group}, read.materials, ExportBuildState{}, ExportSettings{}, tmp.path(),
                                   tmp.path() / "s", "export-00000007", tmp.path() / "result.json");
    CHECK_FALSE(job["params"]["materials"][0].contains("glass"));
    CHECK(job["params"]["materials"][1]["glass"] == true);

    file["materials"][1]["glass"] = "yes";
    writeText(tmp.path() / "build" / "materials.json", file.dump(2));
    CHECK(readBuiltMaterials(tmp.path()).status.code == ErrorCode::BadFile);
}

TEST_CASE("the link report keeps its engine notes", "[core][contract050][link]") {
    TempDir tmp("contract050-link");
    EngineLinkReport report;
    report.link = std::string(kUnrealLinkId);
    report.jobId = "link-3f9a07c1";
    report.contentPath = "/Game/Plynth/Flat";
    report.reportFile = linkFolder(tmp.path(), kUnrealLinkId) / pathFromUtf8(kLinkReportFileName);
    CHECK_FALSE(engineLinkReportToJson(report).contains("notes"));

    report.notes = {"Unreal Engine 5.8 has no displacement output on the master material."};
    const Json json = engineLinkReportToJson(report);
    CHECK(json["notes"].size() == 1);
    INFO(schemaProblem("link-report.schema.json", loose(json)));
    CHECK(schemaProblem("link-report.schema.json", loose(json)).empty());
    writeText(report.reportFile, json.dump(2));
    const EngineLinkReportRead read = readEngineLinkReport(tmp.path(), kUnrealLinkId);
    requireOk(read.status);
    CHECK(read.report.notes == report.notes);
}

TEST_CASE("crash files live under the settings folder and the library export cache is version 3", "[core][contract050]") {
    CHECK(crashFolder() == settingsFolder() / "crashes");
    CHECK(kMaxCrashFiles == 10);
    CHECK(kLibraryExportVersion == 4);
    CHECK(kExportLibraryManyTask == "export_library_many");
    CHECK(kLibraryBuildCacheFolder == "cache/build");
}

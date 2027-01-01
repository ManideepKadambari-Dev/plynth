#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/ExportGroups.h>
#include <plynth/core/ProjectFiles.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <string>

using namespace plynth;
using plynth::test::readTextFile;
using plynth::test::schemaProblem;
using plynth::test::TempDir;

namespace {

namespace fs = std::filesystem;

// Turns the ordered JSON that core writes into the plain JSON the validator takes.
nlohmann::json plain(const Json& j)
{
    return nlohmann::json::parse(j.dump());
}

// Writes text to export-options.json in a folder.
void writeOptionsText(const fs::path& folder, const std::string& text)
{
    std::ofstream out(folder / "export-options.json", std::ios::binary);
    out << text;
}

// A data file of the export tests.
fs::path dataFile(const std::string& name)
{
    return fs::path(PLYNTH_TEST_DATA_DIR) / "export" / name;
}

// Options with something in every list.
ExportOptions busyOptions()
{
    ExportOptions options;
    options.groups.added = {{"group_1", "Hero"}};
    options.groups.renames = {{"furniture_r1", "Lounge props"}};
    options.groups.merges = {{"furniture_r2", "furniture_r1"}};
    options.groups.moves = {{{"item", "i1"}, "group_1"}, {{"slab", ""}, "structure"}};
    options.links[std::string(kUnrealLinkId)].kit = false; // off is the saved choice; on is the default
    return options;
}

// The Unreal link's options of a set of export options.
EngineLinkOptions unrealOf(const ExportOptions& options)
{
    return engineLinkOptions(options, kUnrealLinkId);
}

}

TEST_CASE("export options survive a round trip and validate against the schema", "[core][exportoptions]") {
    const ExportOptions options = busyOptions();
    const Json json = exportOptionsToJson(options);
    REQUIRE(schemaProblem("export-options.schema.json", plain(json)).empty());
    const ExportOptionsRead back = exportOptionsFromJson(json);
    REQUIRE(back.status.ok());
    REQUIRE(back.options == options);

    REQUIRE(schemaProblem("export-options.schema.json", plain(exportOptionsToJson({}))).empty());
    const ExportOptionsRead defaults = exportOptionsFromJson(exportOptionsToJson({}));
    REQUIRE(defaults.status.ok());
    REQUIRE(defaults.options == ExportOptions{});
}

TEST_CASE("an options file with only the required fields reads as the defaults", "[core][exportoptions]") {
    const Json json = Json::parse(R"({"format": "plynth-export-options", "version": 1})");
    const ExportOptionsRead read = exportOptionsFromJson(json);
    REQUIRE(read.status.ok());
    REQUIRE(read.options == ExportOptions{});
}

TEST_CASE("the sample options file validates and reads", "[core][exportoptions]") {
    const nlohmann::json json = nlohmann::json::parse(readTextFile(dataFile("options_valid.json")));
    // The sample is a version 1 file, so it matches the frozen version 1 schema.
    REQUIRE(schemaProblem("export-options.v1.schema.json", json).empty());
    const ExportOptionsRead read = exportOptionsFromJson(Json::parse(json.dump()));
    REQUIRE(read.status.ok());
    REQUIRE(read.options == busyOptions());
}

TEST_CASE("a missing options file is ok with the defaults", "[core][exportoptions]") {
    const TempDir dir("options-missing");
    const ExportOptionsRead read = readExportOptions(dir.path());
    REQUIRE(read.status.ok());
    REQUIRE_FALSE(read.found);
    REQUIRE(read.options == ExportOptions{});
}

TEST_CASE("an options file with an unknown field is a bad file", "[core][exportoptions]") {
    const TempDir dir("options-unknown");
    writeOptionsText(dir.path(), readTextFile(dataFile("options_unknown_field.json")));
    const ExportOptionsRead read = readExportOptions(dir.path());
    REQUIRE(read.status.code == ErrorCode::BadFile);
    REQUIRE(read.status.message.find("export-options.json") != std::string::npos);
    REQUIRE_FALSE(read.found);
}

TEST_CASE("a newer options file is an unsupported version", "[core][exportoptions]") {
    const TempDir dir("options-version");
    writeOptionsText(dir.path(), readTextFile(dataFile("options_version_newer.json")));
    REQUIRE(readExportOptions(dir.path()).status.code == ErrorCode::UnsupportedVersion);
    // Version 4 still reads.
    writeOptionsText(dir.path(), readTextFile(dataFile("options_version_4.json")));
    REQUIRE(readExportOptions(dir.path()).status.ok());
}

TEST_CASE("malformed options are bad files", "[core][exportoptions]") {
    const TempDir dir("options-bad");
    writeOptionsText(dir.path(), "not json");
    REQUIRE(readExportOptions(dir.path()).status.code == ErrorCode::BadFile);
    writeOptionsText(dir.path(), readTextFile(dataFile("options_bad_move.json")));
    REQUIRE(readExportOptions(dir.path()).status.code == ErrorCode::BadFile);

    const auto code = [](const char* text) { return exportOptionsFromJson(Json::parse(text)).status.code; };
    REQUIRE(code(R"({"format": "other", "version": 1})") == ErrorCode::BadFile);
    REQUIRE(code(R"({"format": "plynth-export-options"})") == ErrorCode::BadFile);
    REQUIRE(code(R"({"format": "plynth-export-options", "version": 1, "groups": {"added": [{"id": "g1", "name": "A"}]}})") ==
            ErrorCode::BadFile);
    REQUIRE(code(R"({"format": "plynth-export-options", "version": 1, "groups": {"renames": [{"group": "a", "name": "---"}]}})") ==
            ErrorCode::BadFile);
    REQUIRE(code(R"({"format": "plynth-export-options", "version": 1, "groups": {"merges": [{"group": "a"}]}})") == ErrorCode::BadFile);
    REQUIRE(code(R"({"format": "plynth-export-options", "version": 1, "kit": {"enabled": "yes"}})") == ErrorCode::BadFile);
    REQUIRE(code(R"({"format": "plynth-export-options", "version": 1, "groups": []})") == ErrorCode::BadFile);
}

TEST_CASE("options are written, read back and removed when they are the defaults", "[core][exportoptions]") {
    const TempDir dir("options-write");
    const fs::path file = dir.path() / "export-options.json";

    plynth::test::requireOk(writeExportOptions(dir.path(), busyOptions()));
    REQUIRE(fs::exists(file));
    REQUIRE(schemaProblem("export-options.schema.json", nlohmann::json::parse(readTextFile(file))).empty());
    const ExportOptionsRead read = readExportOptions(dir.path());
    REQUIRE(read.status.ok());
    REQUIRE(read.found);
    REQUIRE(read.options == busyOptions());

    plynth::test::requireOk(writeExportOptions(dir.path(), {}));
    REQUIRE_FALSE(fs::exists(file));
    plynth::test::requireOk(writeExportOptions(dir.path(), {}));
}

TEST_CASE("a failed write leaves the old options file", "[core][exportoptions]") {
    const TempDir dir("options-fail");
    plynth::test::requireOk(writeExportOptions(dir.path(), busyOptions()));
    const std::string before = readTextFile(dir.path() / "export-options.json");

    // Another program holding the file open makes the replacing step fail.
    const HANDLE holder = CreateFileW((dir.path() / "export-options.json").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    REQUIRE(holder != INVALID_HANDLE_VALUE);
    ExportOptions other;
    other.links[std::string(kUnrealLinkId)].gameplay = true;
    const bool written = writeExportOptions(dir.path(), other).ok();
    CloseHandle(holder);
    REQUIRE_FALSE(written);
    REQUIRE(readTextFile(dir.path() / "export-options.json") == before);
}

TEST_CASE("the starter level switch is on by default and round trips", "[core][exportoptions]") {
    const TempDir dir("options-starter");
    CHECK(EngineLinkOptions{}.starterLevel);
    ExportOptions options;
    options.links[std::string(kUnrealLinkId)].starterLevel = false;
    plynth::test::requireOk(writeExportOptions(dir.path(), options));
    const ExportOptionsRead read = readExportOptions(dir.path());
    plynth::test::requireOk(read.status);
    CHECK_FALSE(unrealOf(read.options).starterLevel);
    const nlohmann::json written = nlohmann::json::parse(readTextFile(dir.path() / "export-options.json"));
    CHECK(written["links"]["unreal"]["starter_level"] == false);
    CHECK(schemaProblem("export-options.schema.json", written).empty());
    // A link file that does not name the switch reads with it on.
    const ExportOptionsRead plain = exportOptionsFromJson(Json::parse(
        R"({"format": "plynth-export-options", "version": 4, "groups": {}, "links": {"unreal": {"gameplay": true}}})"));
    plynth::test::requireOk(plain.status);
    CHECK(unrealOf(plain.options).starterLevel);
    CHECK(exportOptionsFromJson(Json::parse(
        R"({"format": "plynth-export-options", "version": 4, "groups": {}, "links": {"unreal": {"starter_level": 1}}})")).status.ok() == false);
}

TEST_CASE("the schema takes English group names only", "[core][exportoptions]") {
    const auto problem = [](const std::string& name) {
        nlohmann::json json = {{"format", "plynth-export-options"}, {"version", kExportOptionsVersion}, {"groups", {{"renames", {{{"group", "a"}, {"name", name}}}}}}};
        return schemaProblem("export-options.schema.json", json);
    };
    REQUIRE(problem("Living room-2_a").empty());
    REQUIRE_FALSE(problem("K\xC3\xBC" "che").empty());
    REQUIRE_FALSE(problem("\xE0\xA4\xB0\xE0\xA4\xB8\xE0\xA5\x8B\xE0\xA4\x88 2").empty());
    REQUIRE_FALSE(problem("---").empty());
    REQUIRE_FALSE(problem("a.b").empty());
}

TEST_CASE("repairing a bad options file keeps the kit switch and a copy of the old file", "[core][exportoptions]") {
    const TempDir dir("options-repair-name");
    const std::string bad = "{\"format\": \"plynth-export-options\", \"version\": 1, \"groups\": {\"renames\": "
                            "[{\"group\": \"furniture_r1\", \"name\": \"K\xC3\xBC" "che\"}]}, \"kit\": {\"enabled\": false}}";
    writeOptionsText(dir.path(), bad);
    REQUIRE(readExportOptions(dir.path()).status.code == ErrorCode::BadFile);

    const ExportOptionsRepair repair = repairExportOptions(dir.path());
    REQUIRE(repair.status.ok());
    REQUIRE(repair.repaired);
    REQUIRE_FALSE(unrealOf(repair.options).kit);
    REQUIRE(repair.options.groups.empty());
    const ExportOptionsRead after = readExportOptions(dir.path());
    REQUIRE(after.status.ok());
    REQUIRE(after.options == repair.options);
    REQUIRE(readTextFile(dir.path() / "export-options.json.bad") == bad);

    const ExportOptionsRepair again = repairExportOptions(dir.path());
    REQUIRE(again.status.ok());
    REQUIRE_FALSE(again.repaired);
    REQUIRE_FALSE(unrealOf(again.options).kit);
}

TEST_CASE("repairing a file that is not JSON starts from the defaults", "[core][exportoptions]") {
    const TempDir dir("options-repair-json");
    writeOptionsText(dir.path(), "{ not json");
    const ExportOptionsRepair repair = repairExportOptions(dir.path());
    REQUIRE(repair.status.ok());
    REQUIRE(repair.repaired);
    REQUIRE(repair.options == ExportOptions{});
    REQUIRE_FALSE(fs::exists(dir.path() / "export-options.json"));
    REQUIRE(readTextFile(dir.path() / "export-options.json.bad") == "{ not json");
    REQUIRE(readExportOptions(dir.path()).status.ok());
}

TEST_CASE("repairing never touches a newer file or a missing one", "[core][exportoptions]") {
    const TempDir dir("options-repair-newer");
    const ExportOptionsRepair none = repairExportOptions(dir.path());
    REQUIRE(none.status.ok());
    REQUIRE_FALSE(none.repaired);
    REQUIRE_FALSE(fs::exists(dir.path() / "export-options.json"));

    const std::string newer = readTextFile(dataFile("options_version_newer.json"));
    writeOptionsText(dir.path(), newer);
    const ExportOptionsRepair repair = repairExportOptions(dir.path());
    REQUIRE(repair.status.code == ErrorCode::UnsupportedVersion);
    REQUIRE_FALSE(repair.repaired);
    REQUIRE(readTextFile(dir.path() / "export-options.json") == newer);
    REQUIRE_FALSE(fs::exists(dir.path() / "export-options.json.bad"));
}

TEST_CASE("version 1 options read with gameplay data off and are written as the current version", "[core][exportoptions]") {
    const ExportOptionsRead old = exportOptionsFromJson(Json::parse(readTextFile(dataFile("options_valid.json"))));
    REQUIRE(old.status.ok());
    REQUIRE(old.options == busyOptions());
    REQUIRE_FALSE(unrealOf(old.options).gameplay);
    const Json written = exportOptionsToJson(old.options);
    REQUIRE(written["version"] == kExportOptionsVersion);
    REQUIRE_FALSE(written.contains("kit"));
    REQUIRE_FALSE(written.contains("gameplay"));
    REQUIRE(written["links"]["unreal"]["kit"] == false);
    REQUIRE(written["links"]["unreal"]["gameplay"] == false);
    REQUIRE(schemaProblem("export-options.schema.json", plain(written)).empty());
    REQUIRE(exportOptionsFromJson(written).options == old.options);
    // Version 1 had no gameplay switch, so a version 1 file that carries one is bad.
    REQUIRE(exportOptionsFromJson(Json::parse(R"({"format": "plynth-export-options", "version": 1, "gameplay": {"enabled": true}})"))
                .status.code == ErrorCode::BadFile);
}

TEST_CASE("the gameplay switch round trips through a version 2 file", "[core][exportoptions]") {
    const TempDir dir("options-gameplay");
    const nlohmann::json json = nlohmann::json::parse(readTextFile(dataFile("options_gameplay.json")));
    REQUIRE(schemaProblem("export-options.v2.schema.json", json).empty());
    REQUIRE(schemaProblem("export-options.v1.schema.json", json) != "");
    const ExportOptionsRead read = exportOptionsFromJson(Json::parse(json.dump()));
    REQUIRE(read.status.ok());
    REQUIRE(unrealOf(read.options).gameplay);
    REQUIRE(unrealOf(read.options).kit);

    ExportOptions options;
    options.links[std::string(kUnrealLinkId)].gameplay = true;
    plynth::test::requireOk(writeExportOptions(dir.path(), options));
    REQUIRE(readExportOptions(dir.path()).options == options);
    options.links[std::string(kUnrealLinkId)].gameplay = false;
    plynth::test::requireOk(writeExportOptions(dir.path(), options));
    REQUIRE_FALSE(fs::exists(dir.path() / "export-options.json"));

    REQUIRE(exportOptionsFromJson(Json::parse(R"({"format": "plynth-export-options", "version": 2, "gameplay": {"enabled": 1}})"))
                .status.code == ErrorCode::BadFile);
    REQUIRE(exportOptionsFromJson(Json::parse(R"({"format": "plynth-export-options", "version": 2, "gameplay": {"on": true}})"))
                .status.code == ErrorCode::BadFile);
    REQUIRE(exportOptionsFromJson(Json::parse(readTextFile(dataFile("options_version_2.json")))).status.ok());
}

TEST_CASE("repairing a bad options file keeps the gameplay switch", "[core][exportoptions]") {
    const TempDir dir("options-repair-gameplay");
    writeOptionsText(dir.path(), R"({"format": "plynth-export-options", "version": 2, "groups": [], "gameplay": {"enabled": true}})");
    const ExportOptionsRepair repair = repairExportOptions(dir.path());
    REQUIRE(repair.status.ok());
    REQUIRE(repair.repaired);
    REQUIRE(unrealOf(repair.options).gameplay);
}

TEST_CASE("version 1 and 2 options read with the license report off and are written as the current version", "[core][exportoptions]") {
    const ExportOptionsRead v1 = exportOptionsFromJson(Json::parse(readTextFile(dataFile("options_valid.json"))));
    REQUIRE(v1.status.ok());
    CHECK_FALSE(v1.options.licenses.enabled);
    const ExportOptionsRead v2 = exportOptionsFromJson(Json::parse(readTextFile(dataFile("options_gameplay.json"))));
    REQUIRE(v2.status.ok());
    CHECK_FALSE(v2.options.licenses.enabled);
    CHECK(unrealOf(v2.options).gameplay);
    CHECK(unrealOf(v2.options).kit);
    const Json written = exportOptionsToJson(v2.options);
    CHECK(written["version"].get<int>() == kExportOptionsVersion);
    CHECK_FALSE(written["licenses"]["enabled"].get<bool>());
    CHECK(schemaProblem("export-options.v2.schema.json", nlohmann::json::parse(readTextFile(dataFile("options_gameplay.json")))).empty());
    CHECK(exportOptionsFromJson(Json::parse(R"({"format": "plynth-export-options", "version": 2, "licenses": {"enabled": true}})"))
              .status.code == ErrorCode::BadFile);
}

TEST_CASE("the license switch round trips and the defaults still remove the file", "[core][exportoptions]") {
    const TempDir dir("options-licenses");
    ExportOptions options;
    options.licenses.enabled = true;
    plynth::test::requireOk(writeExportOptions(dir.path(), options));
    const ExportOptionsRead read = readExportOptions(dir.path());
    REQUIRE(read.status.ok());
    CHECK(read.options == options);
    CHECK(schemaProblem("export-options.schema.json", nlohmann::json::parse(readTextFile(dir.path() / "export-options.json"))).empty());
    options.licenses.enabled = false;
    plynth::test::requireOk(writeExportOptions(dir.path(), options));
    CHECK_FALSE(fs::exists(dir.path() / "export-options.json"));
    CHECK(exportOptionsFromJson(Json::parse(R"({"format": "plynth-export-options", "version": 3, "licenses": {"enabled": "on"}})"))
              .status.where == "/licenses/enabled");
}

TEST_CASE("repairing a bad options file keeps the license switch", "[core][exportoptions]") {
    const TempDir dir("options-repair-licenses");
    writeOptionsText(dir.path(), R"({"format": "plynth-export-options", "version": 3, "groups": [], "licenses": {"enabled": true}})");
    const ExportOptionsRepair repair = repairExportOptions(dir.path());
    REQUIRE(repair.status.ok());
    CHECK(repair.repaired);
    CHECK(repair.options.licenses.enabled);
}

TEST_CASE("the version 3 schema is a valid schema", "[core][exportoptions][schema]") {
    const std::string problem = schemaProblem("export-options.v3.schema.json", nlohmann::json::object());
    REQUIRE_FALSE(problem.empty());
    REQUIRE(problem.find("could not read") == std::string::npos);
}

TEST_CASE("a version 3 options file reads its kit and gameplay into the Unreal link and is written as the current version", "[core][exportoptions]") {
    const nlohmann::json file = nlohmann::json::parse(readTextFile(dataFile("options_version_3.json")));
    REQUIRE(schemaProblem("export-options.v3.schema.json", file).empty());
    REQUIRE_FALSE(schemaProblem("export-options.schema.json", file).empty());

    const ExportOptionsRead read = exportOptionsFromJson(Json::parse(file.dump()));
    REQUIRE(read.status.ok());
    const EngineLinkOptions unreal = unrealOf(read.options);
    CHECK(unreal.kit);
    CHECK(unreal.gameplay);
    CHECK(unreal.packMaterials);
    CHECK_FALSE(unreal.grouped.has_value());
    CHECK(unreal.syncAfterBuild);
    CHECK_FALSE(unreal.target.has_value());
    CHECK(read.options.licenses.enabled);
    CHECK(read.options.groups.renames.size() == 1);
    CHECK_FALSE(read.options.kit.enabled);
    CHECK_FALSE(read.options.gameplay.enabled);

    const Json written = exportOptionsToJson(read.options);
    CHECK(written["version"] == kExportOptionsVersion);
    CHECK_FALSE(written.contains("kit"));
    CHECK_FALSE(written.contains("gameplay"));
    CHECK(written["licenses"]["enabled"] == true);
    CHECK(written["links"]["unreal"]["kit"] == true);
    CHECK(written["links"]["unreal"]["gameplay"] == true);
    CHECK(written["links"]["unreal"]["pack_materials"] == true);
    CHECK(written["links"]["unreal"]["grouped"].is_null());
    CHECK(written["links"]["unreal"]["sync_after_build"] == true);
    CHECK(written["links"]["unreal"]["target"].is_null());
    CHECK(schemaProblem("export-options.schema.json", plain(written)).empty());
    CHECK(exportOptionsFromJson(written).options == read.options);

    // Through the project folder: read as version 3, saved as the current version.
    const TempDir dir("options-v3-file");
    writeOptionsText(dir.path(), readTextFile(dataFile("options_version_3.json")));
    const ExportOptionsRead fromFile = readExportOptions(dir.path());
    REQUIRE(fromFile.status.ok());
    REQUIRE(fromFile.options == read.options);
    plynth::test::requireOk(writeExportOptions(dir.path(), fromFile.options));
    const nlohmann::json saved = nlohmann::json::parse(readTextFile(dir.path() / "export-options.json"));
    CHECK(saved["version"] == kExportOptionsVersion);
    CHECK(schemaProblem("export-options.schema.json", saved).empty());
    CHECK(readExportOptions(dir.path()).options == read.options);
}

TEST_CASE("every link setting round trips and a link at its defaults is left out", "[core][exportoptions]") {
    ExportOptions options;
    EngineLinkOptions& link = options.links[std::string(kUnrealLinkId)];
    link.packMaterials = false;
    link.grouped = true;
    link.kit = false;
    link.gameplay = false;
    link.syncAfterBuild = false;
    link.liveSync = false;
    link.target = EngineTarget{"MyGame", pathFromUtf8("C:/Unreal/MyGame"), "5.8.0"};
    const Json json = exportOptionsToJson(options);
    REQUIRE(schemaProblem("export-options.schema.json", plain(json)).empty());
    CHECK(json["links"]["unreal"]["pack_materials"] == false);
    CHECK(json["links"]["unreal"]["grouped"] == true);
    CHECK(json["links"]["unreal"]["kit"] == false);
    CHECK(json["links"]["unreal"]["sync_after_build"] == false);
    CHECK(json["links"]["unreal"]["live_sync"] == false);
    CHECK(json["links"]["unreal"]["target"]["project_name"] == "MyGame");
    CHECK(json["links"]["unreal"]["target"]["project_root"] == "C:/Unreal/MyGame");
    CHECK(json["links"]["unreal"]["target"]["engine_version"] == "5.8.0");
    const ExportOptionsRead back = exportOptionsFromJson(json);
    REQUIRE(back.status.ok());
    CHECK(back.options == options);

    options.links[std::string(kUnrealLinkId)].grouped = false;
    CHECK(exportOptionsFromJson(exportOptionsToJson(options)).options == options);

    // A link with only default settings is not written and reads back as no entry.
    ExportOptions defaults;
    defaults.links[std::string(kUnrealLinkId)] = EngineLinkOptions{};
    const Json empty = exportOptionsToJson(defaults);
    CHECK(empty["links"].empty());
    CHECK(exportOptionsFromJson(empty).options == ExportOptions{});
    const TempDir dir("options-default-link");
    plynth::test::requireOk(writeExportOptions(dir.path(), defaults));
    CHECK_FALSE(fs::exists(dir.path() / "export-options.json"));
    const Json explicitDefaults =
        Json::parse(R"({"format": "plynth-export-options", "version": 4, "links": {"unreal": {}}})");
    CHECK(exportOptionsFromJson(explicitDefaults).options == ExportOptions{});
}

TEST_CASE("a version 4 options file refuses the old switches and bad link settings", "[core][exportoptions]") {
    const auto read = [](const char* text) { return exportOptionsFromJson(Json::parse(text)).status; };
    CHECK(read(R"({"format": "plynth-export-options", "version": 4, "kit": {"enabled": true}})").code == ErrorCode::BadFile);
    CHECK(read(R"({"format": "plynth-export-options", "version": 4, "gameplay": {"enabled": true}})").code == ErrorCode::BadFile);
    CHECK(read(R"({"format": "plynth-export-options", "version": 3, "links": {}})").code == ErrorCode::BadFile);
    CHECK(read(R"({"format": "plynth-export-options", "version": 4, "links": []})").code == ErrorCode::BadFile);
    CHECK(read(R"({"format": "plynth-export-options", "version": 4, "links": {"other": {}}})").code == ErrorCode::BadFile);
    CHECK(read(R"({"format": "plynth-export-options", "version": 4, "links": {"unreal": {"speed": 1}}})").code == ErrorCode::BadFile);
    const Status grouped = read(R"({"format": "plynth-export-options", "version": 4, "links": {"unreal": {"grouped": "yes"}}})");
    CHECK(grouped.code == ErrorCode::BadFile);
    CHECK(grouped.where == "/links/unreal/grouped");
    CHECK(read(R"({"format": "plynth-export-options", "version": 4, "links": {"unreal": {"kit": 1}}})").where == "/links/unreal/kit");
    CHECK(read(R"({"format": "plynth-export-options", "version": 4, "links": {"unreal": {"target": {"project_name": "A"}}}})").code ==
          ErrorCode::BadFile);
    CHECK(read(R"({"format": "plynth-export-options", "version": 4, "links": {"unreal": {"target": {"project_name": "", "project_root": "C:/A", "engine_version": ""}}}})")
              .where == "/links/unreal/target/project_name");
    CHECK(read(R"({"format": "plynth-export-options", "version": 4, "links": {"unreal": {"grouped": null, "target": null}}})").ok());
}

TEST_CASE("engineLinkOptions gives the defaults for a link with no entry and linkGrouped follows the export mode", "[core][exportoptions]") {
    ExportOptions options;
    CHECK(engineLinkOptions(options, kUnrealLinkId) == EngineLinkOptions{});
    CHECK(engineLinkOptions(options, "unity") == EngineLinkOptions{});
    CHECK(engineLinkOptions(options, kUnrealLinkId).kit);
    options.links[std::string(kUnrealLinkId)].kit = false;
    CHECK_FALSE(engineLinkOptions(options, kUnrealLinkId).kit);
    CHECK(engineLinkOptions(options, "unity").kit);

    Project project;
    EngineLinkOptions link;
    project.settings.exportMode = ExportMode::Single;
    CHECK_FALSE(linkGrouped(link, project));
    project.settings.exportMode = ExportMode::Grouped;
    CHECK(linkGrouped(link, project));
    link.grouped = false;
    CHECK_FALSE(linkGrouped(link, project));
    project.settings.exportMode = ExportMode::Single;
    link.grouped = true;
    CHECK(linkGrouped(link, project));
}

TEST_CASE("repairing a bad version 4 file keeps the Unreal link settings", "[core][exportoptions]") {
    const TempDir dir("options-repair-links");
    writeOptionsText(dir.path(), R"({"format": "plynth-export-options", "version": 4, "groups": [], )"
                                 R"("links": {"unreal": {"kit": true, "pack_materials": false}}})");
    REQUIRE(readExportOptions(dir.path()).status.code == ErrorCode::BadFile);
    const ExportOptionsRepair repair = repairExportOptions(dir.path());
    REQUIRE(repair.status.ok());
    CHECK(repair.repaired);
    CHECK(unrealOf(repair.options).kit);
    CHECK_FALSE(unrealOf(repair.options).packMaterials);
    CHECK(readExportOptions(dir.path()).options == repair.options);
}

TEST_CASE("the modular kit is on unless the file says it is off", "[core][exportoptions][kit]") {
    CHECK(EngineLinkOptions{}.kit);
    CHECK(unrealOf(ExportOptions{}).kit);

    // A file that never set it: no links, an empty link, or a link that sets something else.
    for (const char* text : {R"({"format": "plynth-export-options", "version": 5})",
                             R"({"format": "plynth-export-options", "version": 5, "links": {"unreal": {}}})",
                             R"({"format": "plynth-export-options", "version": 5, "links": {"unreal": {"pack_materials": false}}})",
                             R"({"format": "plynth-export-options", "version": 4, "links": {"unreal": {"gameplay": true}}})"}) {
        const ExportOptionsRead read = exportOptionsFromJson(Json::parse(text));
        REQUIRE(read.status.ok());
        CHECK(unrealOf(read.options).kit);
    }

    // An explicit off is kept, and it is written even when nothing else in the link changed.
    const ExportOptionsRead off = exportOptionsFromJson(
        Json::parse(R"({"format": "plynth-export-options", "version": 5, "links": {"unreal": {"kit": false}}})"));
    REQUIRE(off.status.ok());
    CHECK_FALSE(unrealOf(off.options).kit);
    const Json written = exportOptionsToJson(off.options);
    CHECK(written["links"]["unreal"]["kit"] == false);
    CHECK(schemaProblem("export-options.schema.json", plain(written)).empty());
    CHECK(exportOptionsFromJson(written).options == off.options);

    // A version 3 file that never set the kit reads as on; one that turned it off stays off.
    const ExportOptionsRead oldOn = exportOptionsFromJson(
        Json::parse(R"({"format": "plynth-export-options", "version": 3, "gameplay": {"enabled": true}})"));
    REQUIRE(oldOn.status.ok());
    CHECK(unrealOf(oldOn.options).kit);
    const ExportOptionsRead oldOff = exportOptionsFromJson(
        Json::parse(R"({"format": "plynth-export-options", "version": 3, "kit": {"enabled": false}})"));
    REQUIRE(oldOff.status.ok());
    CHECK_FALSE(unrealOf(oldOff.options).kit);

    // Saved and read back through the project folder: off survives, on leaves no file.
    const TempDir dir("options-kit-default");
    ExportOptions options;
    plynth::test::requireOk(writeExportOptions(dir.path(), options));
    CHECK_FALSE(fs::exists(dir.path() / "export-options.json"));
    options.links[std::string(kUnrealLinkId)].kit = false;
    plynth::test::requireOk(writeExportOptions(dir.path(), options));
    const ExportOptionsRead back = readExportOptions(dir.path());
    REQUIRE(back.status.ok());
    CHECK_FALSE(unrealOf(back.options).kit);
    options.links[std::string(kUnrealLinkId)].kit = true;
    plynth::test::requireOk(writeExportOptions(dir.path(), options));
    CHECK_FALSE(fs::exists(dir.path() / "export-options.json"));
}

TEST_CASE("the send set has names and round trips through its list", "[core][exportoptions][send]") {
    CHECK(EngineSendSet{} == EngineSendSet{true, true, true});
    CHECK(engineSendSetNames(EngineSendSet{}) == std::vector<std::string>{"shell", "openings", "props"});
    CHECK(engineSendSetNames(EngineSendSet{false, true, false}) == std::vector<std::string>{"openings"});

    const auto set = engineSendSetFromNames({"props", "shell"});
    REQUIRE(set);
    CHECK(*set == EngineSendSet{true, false, true});
    CHECK_FALSE(engineSendSetFromNames({}));
    CHECK_FALSE(engineSendSetFromNames({"shell", "shell"}));
    CHECK_FALSE(engineSendSetFromNames({"roof"}));

    CHECK(splitSendNames("shell, props") == std::vector<std::string>{"shell", "props"});
    CHECK(splitSendNames("openings") == std::vector<std::string>{"openings"});
    CHECK(splitSendNames(" , ").empty());
    CHECK_FALSE(engineSendSetFromNames(splitSendNames("")));
}

TEST_CASE("the version 6 link settings round trip, validate and are left out at their defaults", "[core][exportoptions][send]") {
    CHECK(kExportOptionsVersion == 7);
    CHECK(EngineLinkOptions{}.send == EngineSendSet{});
    CHECK(EngineLinkOptions{}.spatiallyLoaded);
    CHECK(EngineLinkOptions{}.doorClass.empty());
    CHECK(SharedExportOptions{} == SharedExportOptions{false, false, false, false, false});

    ExportOptions options;
    EngineLinkOptions& link = options.links[std::string(kUnrealLinkId)];
    link.send = EngineSendSet{true, false, true};
    link.doorClass = "/Game/Gameplay/BP_MyDoor";
    link.windowClass = "/Game/Gameplay/BP_MyWindow";
    link.lightClass = "/Game/Gameplay/BP_MyLight";
    link.spatiallyLoaded = false;
    link.hlodLayer = "/Game/Plynth/HLOD_Plynth_Buildings";
    options.shared.splitInterior = true;
    options.shared.exteriorVersion = true;
    link.buildingType = "Corner shop";
    const Json json = exportOptionsToJson(options);
    CHECK(json["version"] == 7);
    CHECK(json["links"]["unreal"]["send"] == Json::array({"shell", "props"}));
    CHECK(json["links"]["unreal"]["door_class"] == "/Game/Gameplay/BP_MyDoor");
    CHECK(json["links"]["unreal"]["spatially_loaded"] == false);
    CHECK(json["links"]["unreal"]["hlod_layer"] == "/Game/Plynth/HLOD_Plynth_Buildings");
    CHECK(json["shared"]["split_interior"] == true);
    CHECK(json["shared"]["exterior_version"] == true);
    CHECK_FALSE(json["links"]["unreal"].contains("split_interior"));
    CHECK_FALSE(json["links"]["unreal"].contains("exterior_version"));
    CHECK(json["links"]["unreal"]["building_type"] == "Corner shop");
    CHECK(schemaProblem("export-options.schema.json", plain(json)).empty());
    const ExportOptionsRead back = exportOptionsFromJson(json);
    REQUIRE(back.status.ok());
    CHECK(back.options == options);

    // Only the settings that differ are written.
    ExportOptions small;
    small.links[std::string(kUnrealLinkId)].send = EngineSendSet{false, true, true};
    const Json smallJson = exportOptionsToJson(small);
    CHECK(smallJson["links"]["unreal"]["send"] == Json::array({"openings", "props"}));
    CHECK_FALSE(smallJson["links"]["unreal"].contains("door_class"));
    CHECK_FALSE(smallJson["links"]["unreal"].contains("spatially_loaded"));
    CHECK_FALSE(smallJson["links"]["unreal"].contains("hlod_layer"));
    CHECK_FALSE(smallJson["links"]["unreal"].contains("split_interior"));
    CHECK_FALSE(smallJson["links"]["unreal"].contains("exterior_version"));
    CHECK_FALSE(smallJson["links"]["unreal"].contains("building_type"));
    CHECK(schemaProblem("export-options.schema.json", plain(smallJson)).empty());

    // A link at its defaults still leaves no entry.
    CHECK(exportOptionsToJson(ExportOptions{})["links"].empty());
}

TEST_CASE("bad version 6 link settings are refused with the field named", "[core][exportoptions][send]") {
    const auto where = [](const char* link) {
        const std::string text = std::string(R"({"format": "plynth-export-options", "version": 6, "links": {"unreal": )") + link + "}}";
        const ExportOptionsRead read = exportOptionsFromJson(Json::parse(text));
        CHECK(read.status.code == ErrorCode::BadFile);
        return read.status.where;
    };
    CHECK(where(R"({"send": []})") == "/links/unreal/send");
    CHECK(where(R"({"send": ["shell", "shell"]})") == "/links/unreal/send");
    CHECK(where(R"({"send": ["walls"]})") == "/links/unreal/send");
    CHECK(where(R"({"send": "shell"})") == "/links/unreal/send");
    CHECK(where(R"({"door_class": "BP_Door"})") == "/links/unreal/door_class");
    CHECK(where(R"({"window_class": 3})") == "/links/unreal/window_class");
    CHECK(where(R"({"light_class": "/Game/My Light"})") == "/links/unreal/light_class");
    CHECK(where(R"({"spatially_loaded": "yes"})") == "/links/unreal/spatially_loaded");
    CHECK(where(R"({"hlod_layer": "HLOD"})") == "/links/unreal/hlod_layer");
    CHECK(where(R"({"split_interior": "yes"})") == "/links/unreal/split_interior");
    CHECK(where(R"({"exterior_version": 1})") == "/links/unreal/exterior_version");
    CHECK(where(R"({"building_type": " House"})") == "/links/unreal/building_type");
    CHECK(where(R"({"building_type": "Shop/Office"})") == "/links/unreal/building_type");
    CHECK(where(R"({"colour": 1})") == "/links/unreal/colour");
    CHECK_FALSE(schemaProblem("export-options.schema.json",
                              nlohmann::json::parse(R"({"format": "plynth-export-options", "version": 6, "links": {"unreal": {"send": []}}})")).empty());
}

TEST_CASE("the Nanite, distance version and light distance settings stay in version 6 and are written only when changed", "[core][exportoptions][draw]") {
    CHECK(EngineLinkOptions{}.nanite);
    CHECK(EngineLinkOptions{}.lods);
    CHECK(EngineLinkOptions{}.lightDistance == kDefaultLightDistance);

    ExportOptions options;
    EngineLinkOptions& link = options.links[std::string(kUnrealLinkId)];
    link.nanite = false;
    link.lods = false;
    link.lightDistance = 0.0;
    const Json json = exportOptionsToJson(options);
    CHECK(json["version"] == kExportOptionsVersion);
    CHECK(json["links"]["unreal"]["nanite"] == false);
    CHECK(json["links"]["unreal"]["lods"] == false);
    CHECK(json["links"]["unreal"]["light_distance"] == 0.0);
    CHECK(schemaProblem("export-options.schema.json", plain(json)).empty());
    const ExportOptionsRead back = exportOptionsFromJson(json);
    REQUIRE(back.status.ok());
    CHECK(back.options == options);

    ExportOptions small;
    small.links[std::string(kUnrealLinkId)].lightDistance = 25.0;
    const Json smallJson = exportOptionsToJson(small);
    CHECK(smallJson["links"]["unreal"]["light_distance"] == 25.0);
    CHECK_FALSE(smallJson["links"]["unreal"].contains("nanite"));
    CHECK_FALSE(smallJson["links"]["unreal"].contains("lods"));

    const auto where = [](const char* inner) {
        const std::string text = std::string(R"({"format": "plynth-export-options", "version": 6, "links": {"unreal": )") + inner + "}}";
        const ExportOptionsRead read = exportOptionsFromJson(Json::parse(text));
        CHECK(read.status.code == ErrorCode::BadFile);
        return read.status.where;
    };
    CHECK(where(R"({"nanite": "off"})") == "/links/unreal/nanite");
    CHECK(where(R"({"lods": 0})") == "/links/unreal/lods");
    CHECK(where(R"({"light_distance": -1})") == "/links/unreal/light_distance");
    CHECK(where(R"({"light_distance": 20000})") == "/links/unreal/light_distance");
    CHECK(where(R"({"light_distance": "far"})") == "/links/unreal/light_distance");
}

TEST_CASE("the small props switch stays in version 6 and is written only when off", "[core][exportoptions][draw]") {
    CHECK(EngineLinkOptions{}.cheapSmallProps);
    ExportOptions options;
    options.links[std::string(kUnrealLinkId)].cheapSmallProps = false;
    const Json json = exportOptionsToJson(options);
    CHECK(json["version"] == kExportOptionsVersion);
    CHECK(json["links"]["unreal"]["cheap_small_props"] == false);
    CHECK(schemaProblem("export-options.schema.json", plain(json)).empty());
    const ExportOptionsRead back = exportOptionsFromJson(json);
    REQUIRE(back.status.ok());
    CHECK(back.options == options);
    ExportOptions plainOptions;
    plainOptions.links[std::string(kUnrealLinkId)].lightDistance = 25.0;
    CHECK_FALSE(exportOptionsToJson(plainOptions)["links"]["unreal"].contains("cheap_small_props"));

    const std::string text = R"({"format": "plynth-export-options", "version": 6, "links": {"unreal": {"cheap_small_props": "off"}}})";
    const ExportOptionsRead bad = exportOptionsFromJson(Json::parse(text));
    CHECK(bad.status.code == ErrorCode::BadFile);
    CHECK(bad.status.where == "/links/unreal/cheap_small_props");
}

TEST_CASE("the merge parts switch stays in version 6 and is written only when off", "[core][exportoptions][draw]") {
    CHECK(EngineLinkOptions{}.mergeParts);
    ExportOptions options;
    options.links[std::string(kUnrealLinkId)].mergeParts = false;
    const Json json = exportOptionsToJson(options);
    CHECK(json["version"] == kExportOptionsVersion);
    CHECK(json["links"]["unreal"]["merge_parts"] == false);
    CHECK(schemaProblem("export-options.schema.json", plain(json)).empty());
    const ExportOptionsRead back = exportOptionsFromJson(json);
    REQUIRE(back.status.ok());
    CHECK(back.options == options);
    ExportOptions plainOptions;
    plainOptions.links[std::string(kUnrealLinkId)].lightDistance = 25.0;
    CHECK_FALSE(exportOptionsToJson(plainOptions)["links"]["unreal"].contains("merge_parts"));

    const std::string text = R"({"format": "plynth-export-options", "version": 6, "links": {"unreal": {"merge_parts": "off"}}})";
    const ExportOptionsRead bad = exportOptionsFromJson(Json::parse(text));
    CHECK(bad.status.code == ErrorCode::BadFile);
    CHECK(bad.status.where == "/links/unreal/merge_parts");
}

TEST_CASE("the openings settings stay in version 6 and are written only when changed", "[core][exportoptions][openings]") {
    CHECK(EngineLinkOptions{}.openingsNear);
    CHECK(EngineLinkOptions{}.openingsRadius == kDefaultOpeningsRadius);
    CHECK(kDefaultOpeningsRadius == 30.0);

    ExportOptions options;
    EngineLinkOptions& link = options.links[std::string(kUnrealLinkId)];
    link.openingsNear = false;
    link.openingsRadius = 12.5;
    const Json json = exportOptionsToJson(options);
    CHECK(json["version"] == kExportOptionsVersion);
    CHECK(json["links"]["unreal"]["openings"] == "always");
    CHECK(json["links"]["unreal"]["openings_radius"] == 12.5);
    CHECK(schemaProblem("export-options.schema.json", plain(json)).empty());
    const ExportOptionsRead back = exportOptionsFromJson(json);
    REQUIRE(back.status.ok());
    CHECK(back.options == options);

    ExportOptions plainNear;
    plainNear.links[std::string(kUnrealLinkId)].nanite = false;
    const Json nearJson = exportOptionsToJson(plainNear);
    CHECK_FALSE(nearJson["links"]["unreal"].contains("openings"));
    CHECK_FALSE(nearJson["links"]["unreal"].contains("openings_radius"));
    const ExportOptionsRead named = exportOptionsFromJson(
        Json::parse(R"({"format": "plynth-export-options", "version": 6, "links": {"unreal": {"openings": "near"}}})"));
    REQUIRE(named.status.ok());
    // "near" is the default, so the read may keep no Unreal entry at all; either way the openings are near.
    const auto unrealLink = named.options.links.find(std::string(kUnrealLinkId));
    CHECK((unrealLink == named.options.links.end() || unrealLink->second.openingsNear));

    const auto where = [](const char* inner) {
        const std::string text = std::string(R"({"format": "plynth-export-options", "version": 6, "links": {"unreal": )") + inner + "}}";
        const ExportOptionsRead read = exportOptionsFromJson(Json::parse(text));
        CHECK(read.status.code == ErrorCode::BadFile);
        return read.status.where;
    };
    CHECK(where(R"({"openings": "sometimes"})") == "/links/unreal/openings");
    CHECK(where(R"({"openings": true})") == "/links/unreal/openings");
    CHECK(where(R"({"openings_radius": 0})") == "/links/unreal/openings_radius");
    CHECK(where(R"({"openings_radius": 20000})") == "/links/unreal/openings_radius");
    CHECK(where(R"({"openings_radius": "far"})") == "/links/unreal/openings_radius");
}

TEST_CASE("a version 5 options file reads with send all on and no classes and is written as version 6", "[core][exportoptions][send]") {
    const ExportOptionsRead old = exportOptionsFromJson(Json::parse(
        R"({"format": "plynth-export-options", "version": 5, "links": {"unreal": {"pack_materials": false, "kit": false}}})"));
    REQUIRE(old.status.ok());
    const EngineLinkOptions link = unrealOf(old.options);
    CHECK(link.send == EngineSendSet{});
    CHECK(link.doorClass.empty());
    CHECK(link.windowClass.empty());
    CHECK(link.lightClass.empty());
    CHECK(link.spatiallyLoaded);
    CHECK(link.hlodLayer.empty());
    CHECK(old.options.shared == SharedExportOptions{});
    CHECK(link.buildingType.empty());
    CHECK_FALSE(link.packMaterials);
    CHECK_FALSE(link.kit);
    const Json written = exportOptionsToJson(old.options);
    CHECK(written["version"] == 7);
    CHECK(exportOptionsFromJson(written).options == old.options);

    // A project folder keeps the old file in backup when the options are written again.
    const TempDir dir("options-v5-migration");
    writeOptionsText(dir.path(), R"({"format": "plynth-export-options", "version": 5, "links": {"unreal": {"gameplay": true}}})");
    const ExportOptionsRead read = readExportOptions(dir.path());
    REQUIRE(read.status.ok());
    CHECK(unrealOf(read.options).gameplay);
    CHECK(unrealOf(read.options).send == EngineSendSet{});
    plynth::test::requireOk(writeExportOptions(dir.path(), read.options));
    const Json saved = Json::parse(readTextFile(dir.path() / "export-options.json"));
    CHECK(saved["version"] == 7);
    CHECK(schemaProblem("export-options.schema.json", plain(saved)).empty());
}

TEST_CASE("building types and Unreal content paths are checked as the link options take them", "[core][exportoptions][send]") {
    CHECK(isBuildingType("House"));
    CHECK(isBuildingType("Corner shop"));
    CHECK(isBuildingType("Tower_2-B"));
    CHECK_FALSE(isBuildingType(""));
    CHECK_FALSE(isBuildingType(" House"));
    CHECK_FALSE(isBuildingType("Shop/Office"));
    CHECK_FALSE(isBuildingType(std::string(41, 'a')));
    CHECK(isUnrealContentPath("/Game/Gameplay/BP_MyDoor"));
    CHECK_FALSE(isUnrealContentPath("BP_MyDoor"));
    CHECK_FALSE(isUnrealContentPath("/Game/My Door"));
}

TEST_CASE("the shared atlas, trim sheet and wear switches round trip and are written only when on", "[core][export][sheets]") {
    ExportOptions options;
    CHECK(exportOptionsToJson(options).at("links").empty());
    CHECK_FALSE(exportOptionsToJson(options).contains("shared"));

    options.shared.atlas = true;
    options.shared.bakeWear = true;
    const nlohmann::ordered_json json = exportOptionsToJson(options);
    const auto& stored = json.at("shared");
    CHECK(stored.at("atlas") == true);
    CHECK(stored.at("bake_wear") == true);
    CHECK_FALSE(stored.contains("trim_sheets"));
    CHECK(json.at("links").empty());
    CHECK(schemaProblem("export-options.schema.json", nlohmann::json::parse(json.dump())).empty());

    const ExportOptionsRead back = exportOptionsFromJson(json);
    CHECK(back.status.ok());
    CHECK(back.options.shared == options.shared);
}

TEST_CASE("a version 6 file reads the shared choices from links.unreal and is written as version 7", "[core][exportoptions][shared]") {
    const ExportOptionsRead old = exportOptionsFromJson(Json::parse(
        R"({"format": "plynth-export-options", "version": 6, "links": {"unreal": {"atlas": true, "trim_sheets": true,
            "bake_wear": true, "split_interior": true, "exterior_version": true, "kit": false}}})"));
    REQUIRE(old.status.ok());
    CHECK(old.options.shared == SharedExportOptions{true, true, true, true, true});
    CHECK_FALSE(unrealOf(old.options).kit);
    const Json written = exportOptionsToJson(old.options);
    CHECK(written["version"] == 7);
    CHECK(written["shared"].size() == 5);
    CHECK_FALSE(written["links"]["unreal"].contains("atlas"));
    CHECK_FALSE(written["links"]["unreal"].contains("split_interior"));
    CHECK(schemaProblem("export-options.schema.json", plain(written)).empty());
    CHECK(exportOptionsFromJson(written).options == old.options);

    // Only the keys that were on move; a link left with defaults after the move is dropped.
    const ExportOptionsRead partial = exportOptionsFromJson(Json::parse(
        R"({"format": "plynth-export-options", "version": 6, "links": {"unreal": {"atlas": true}}})"));
    REQUIRE(partial.status.ok());
    CHECK(partial.options.shared.atlas);
    CHECK_FALSE(partial.options.shared.trimSheets);
    CHECK(partial.options.links.empty());

    // A file that never had them reads with none on.
    const ExportOptionsRead none = exportOptionsFromJson(Json::parse(
        R"({"format": "plynth-export-options", "version": 6, "links": {"unreal": {"gameplay": true}}})"));
    REQUIRE(none.status.ok());
    CHECK(none.options.shared == SharedExportOptions{});

    // A version 6 file must not carry the version 7 key.
    CHECK_FALSE(exportOptionsFromJson(Json::parse(R"({"format": "plynth-export-options", "version": 6, "shared": {"atlas": true}})")).status.ok());
}

TEST_CASE("a version 7 file refuses the shared keys under links.unreal and bad shared values", "[core][exportoptions][shared]") {
    for (const char* key : {"atlas", "trim_sheets", "bake_wear", "split_interior", "exterior_version"}) {
        INFO(key);
        const Json file = Json{{"format", "plynth-export-options"}, {"version", 7}, {"links", {{"unreal", {{key, true}}}}}};
        const ExportOptionsRead read = exportOptionsFromJson(file);
        CHECK_FALSE(read.status.ok());
        CHECK(read.status.code == ErrorCode::BadFile);
    }
    const auto readShared = [](const char* sharedJson) {
        return exportOptionsFromJson(Json::parse(std::string(R"({"format": "plynth-export-options", "version": 7, "shared": )") + sharedJson + "}"));
    };
    CHECK(readShared(R"({"atlas": true, "bake_wear": true})").options.shared == SharedExportOptions{true, false, true, false, false});
    CHECK(readShared("{}").status.ok());
    CHECK_FALSE(readShared(R"({"atlas": "yes"})").status.ok());
    CHECK_FALSE(readShared(R"({"unknown": true})").status.ok());
    CHECK_FALSE(readShared("[true]").status.ok());
}

TEST_CASE("shared choices only in the options make the file, and all off removes it", "[core][exportoptions][shared]") {
    const TempDir dir("options-shared-file");
    ExportOptions options;
    options.shared.trimSheets = true;
    plynth::test::requireOk(writeExportOptions(dir.path(), options));
    REQUIRE(std::filesystem::exists(dir.path() / "export-options.json"));
    const ExportOptionsRead read = readExportOptions(dir.path());
    REQUIRE(read.status.ok());
    CHECK(read.options.shared.trimSheets);

    plynth::test::requireOk(writeExportOptions(dir.path(), ExportOptions{}));
    CHECK_FALSE(std::filesystem::exists(dir.path() / "export-options.json"));
}

TEST_CASE("saved shared choices switch on the export shaping and never switch one off", "[core][exportoptions][shared]") {
    ExportShaping shaping;
    shaping.bakeWear = true;
    SharedExportOptions shared;
    shared.atlas = true;
    shared.splitInterior = true;
    applySharedExportOptions(shaping, shared);
    CHECK(shaping.atlas);
    CHECK(shaping.bakeWear);
    CHECK(shaping.splitInterior);
    CHECK_FALSE(shaping.trimSheet);
    CHECK_FALSE(shaping.exteriorOnly);
}

TEST_CASE("shell only round trips, is unknown to version 6 and reaches the shaping", "[core][exportoptions][shared][shellonly]") {
    ExportOptions options;
    options.shared.shellOnly = true;
    const Json json = exportOptionsToJson(options);
    CHECK(json.at("version") == 7);
    CHECK(json.at("shared") == Json{{"shell_only", true}});
    CHECK(schemaProblem("export-options.schema.json", plain(json)).empty());
    const ExportOptionsRead back = exportOptionsFromJson(json);
    REQUIRE(back.status.ok());
    CHECK(back.options == options);
    CHECK_FALSE(exportOptionsFromJson(Json::parse(
        R"({"format": "plynth-export-options", "version": 6, "links": {"unreal": {"shell_only": true}}})")).status.ok());
    CHECK_FALSE(exportOptionsFromJson(Json::parse(
        R"({"format": "plynth-export-options", "version": 7, "shared": {"shell_only": 1}})")).status.ok());

    ExportShaping shaping;
    applySharedExportOptions(shaping, SharedExportOptions{});
    CHECK_FALSE(shaping.shellOnly);
    applySharedExportOptions(shaping, options.shared);
    CHECK(shaping.shellOnly);
}

TEST_CASE("the variation, copy variations, far glass and fake interiors round trip and are left out at their defaults", "[core][exportoptions][looks]") {
    CHECK(EngineLinkOptions{}.variation == EngineVariation{});
    CHECK(EngineLinkOptions{}.farGlassDistance == kDefaultFarGlassDistance);
    CHECK_FALSE(EngineLinkOptions{}.fakeInteriors);

    ExportOptions options;
    EngineLinkOptions& link = options.links[std::string(kUnrealLinkId)];
    link.variation = EngineVariation{{0.9, 1.0, 1.1}, 0.25, 0.5, 1.0};
    link.copyVariations["Villa 2"] = EngineVariation{{1.0, 1.0, 1.0}, 0.0, 0.75, 0.0};
    link.farGlassDistance = 80.0;
    link.fakeInteriors = true;
    link.interiorsFolder = "D:/Pictures/Rooms";
    const Json json = exportOptionsToJson(options);
    const Json& stored = json["links"]["unreal"];
    CHECK(stored["variation"]["tint"] == Json::array({0.9, 1.0, 1.1}));
    CHECK(stored["variation"]["random"] == 1.0);
    CHECK(stored["copy_variations"]["Villa 2"]["dirt"] == 0.75);
    CHECK(stored["far_glass_distance"] == 80.0);
    CHECK(stored["fake_interiors"] == true);
    CHECK(stored["interiors_folder"] == "D:/Pictures/Rooms");
    CHECK(schemaProblem("export-options.schema.json", plain(json)).empty());
    const ExportOptionsRead back = exportOptionsFromJson(json);
    REQUIRE(back.status.ok());
    CHECK(back.options == options);

    ExportOptions only;
    only.links[std::string(kUnrealLinkId)].fakeInteriors = true;
    const Json small = exportOptionsToJson(only);
    for (const char* key : {"variation", "copy_variations", "far_glass_distance", "interiors_folder"}) {
        CHECK_FALSE(small["links"]["unreal"].contains(key));
    }
    // Far glass is on without a key, a saved 0 is an explicit off that stays off, and the default distance is not written.
    const ExportOptionsRead none = exportOptionsFromJson(Json::parse(
        R"({"format": "plynth-export-options", "version": 6, "links": {"unreal": {"kit": true}}})"));
    REQUIRE(none.status.ok());
    CHECK(engineLinkOptions(none.options, kUnrealLinkId).farGlassDistance == kDefaultFarGlassDistance);
    ExportOptions off;
    off.links[std::string(kUnrealLinkId)].farGlassDistance = 0.0;
    const Json offJson = exportOptionsToJson(off);
    CHECK(offJson["links"]["unreal"]["far_glass_distance"] == 0.0);
    CHECK(schemaProblem("export-options.schema.json", plain(offJson)).empty());
    const ExportOptionsRead offBack = exportOptionsFromJson(offJson);
    REQUIRE(offBack.status.ok());
    CHECK(engineLinkOptions(offBack.options, kUnrealLinkId).farGlassDistance == 0.0);
    ExportOptions standard;
    standard.links[std::string(kUnrealLinkId)].farGlassDistance = kDefaultFarGlassDistance;
    standard.links[std::string(kUnrealLinkId)].fakeInteriors = true;
    CHECK_FALSE(exportOptionsToJson(standard)["links"]["unreal"].contains("far_glass_distance"));
    // A variation that names only some fields keeps the defaults for the others.
    EngineVariation partial;
    plynth::test::requireOk(engineVariationFromJson(Json::parse(R"({"dirt": 0.3})"), "/v", partial));
    CHECK(partial == EngineVariation{{1.0, 1.0, 1.0}, 0.0, 0.3, 0.0});
}

TEST_CASE("bad looks settings are refused with the field named", "[core][exportoptions][looks]") {
    const auto where = [](const char* link) {
        const std::string text = std::string(R"({"format": "plynth-export-options", "version": 6, "links": {"unreal": )") + link + "}}";
        const ExportOptionsRead read = exportOptionsFromJson(Json::parse(text));
        CHECK(read.status.code == ErrorCode::BadFile);
        return read.status.where;
    };
    CHECK(where(R"({"variation": {"tint": [1, 1]}})") == "/links/unreal/variation/tint");
    CHECK(where(R"({"variation": {"tint": [1, 1, 5]}})") == "/links/unreal/variation/tint");
    CHECK(where(R"({"variation": {"wear": 1.5}})") == "/links/unreal/variation/wear");
    CHECK(where(R"({"variation": {"shine": 1}})") == "/links/unreal/variation/shine");
    CHECK(where(R"({"variation": 3})") == "/links/unreal/variation");
    CHECK(where(R"({"copy_variations": []})") == "/links/unreal/copy_variations");
    CHECK(where(R"({"copy_variations": {"A": {"dirt": -1}}})") == "/links/unreal/copy_variations/A/dirt");
    CHECK(where(R"({"far_glass_distance": -2})") == "/links/unreal/far_glass_distance");
    CHECK(where(R"({"fake_interiors": "yes"})") == "/links/unreal/fake_interiors");
    CHECK(where(R"({"interiors_folder": 4})") == "/links/unreal/interiors_folder");
}

TEST_CASE("the packed level switch stays in version 6, is written only when on and must be a boolean", "[core][exportoptions][packed]") {
    CHECK_FALSE(EngineLinkOptions{}.packedLevel);
    ExportOptions off;
    off.links[std::string(kUnrealLinkId)].nanite = false;
    CHECK_FALSE(exportOptionsToJson(off)["links"]["unreal"].contains("packed_level"));

    ExportOptions options;
    options.links[std::string(kUnrealLinkId)].packedLevel = true;
    const Json json = exportOptionsToJson(options);
    CHECK(json["version"] == kExportOptionsVersion);
    CHECK(json["links"]["unreal"]["packed_level"] == true);
    CHECK(schemaProblem("export-options.schema.json", plain(json)).empty());
    const ExportOptionsRead back = exportOptionsFromJson(json);
    REQUIRE(back.status.ok());
    CHECK(back.options == options);

    const auto bad = exportOptionsFromJson(
        Json::parse(R"({"format": "plynth-export-options", "version": 6, "links": {"unreal": {"packed_level": "yes"}}})"));
    CHECK(bad.status.code == ErrorCode::BadFile);
    CHECK(bad.status.where == "/links/unreal/packed_level");
}

TEST_CASE("the rooms floor by floor switch stays in version 7, is written only when on and must be a boolean", "[core][exportoptions][floors]") {
    CHECK_FALSE(EngineLinkOptions{}.interiorFloors);
    ExportOptions off;
    off.links[std::string(kUnrealLinkId)].nanite = false;
    CHECK_FALSE(exportOptionsToJson(off)["links"]["unreal"].contains("interior_floors"));

    ExportOptions options;
    options.links[std::string(kUnrealLinkId)].interiorFloors = true;
    const Json json = exportOptionsToJson(options);
    CHECK(json["version"] == kExportOptionsVersion);
    CHECK(json["links"]["unreal"]["interior_floors"] == true);
    CHECK(schemaProblem("export-options.schema.json", plain(json)).empty());
    const ExportOptionsRead back = exportOptionsFromJson(json);
    REQUIRE(back.status.ok());
    CHECK(back.options == options);

    const auto bad = exportOptionsFromJson(
        Json::parse(R"({"format": "plynth-export-options", "version": 7, "links": {"unreal": {"interior_floors": "yes"}}})"));
    CHECK(bad.status.code == ErrorCode::BadFile);
    CHECK(bad.status.where == "/links/unreal/interior_floors");

    // A building needs enough floors for it.
    ExportShaping shaping;
    CHECK_FALSE(setsFloorsApart(shaping, 40));
    shaping.interiorFloors = true;
    CHECK_FALSE(setsFloorsApart(shaping, kInteriorFloorsLeast - 1));
    CHECK(setsFloorsApart(shaping, kInteriorFloorsLeast));
}

TEST_CASE("the light scale stays in version 6, is written only when set and must be auto or a number up to 100", "[core][exportoptions][lights]") {
    CHECK_FALSE(EngineLinkOptions{}.lightScale.has_value());
    ExportOptions other;
    other.links[std::string(kUnrealLinkId)].nanite = false;
    CHECK_FALSE(exportOptionsToJson(other)["links"]["unreal"].contains("light_scale"));

    ExportOptions options;
    options.links[std::string(kUnrealLinkId)].lightScale = 0.005;
    const Json json = exportOptionsToJson(options);
    CHECK(json["version"] == kExportOptionsVersion);
    CHECK(json["links"]["unreal"]["light_scale"] == 0.005);
    CHECK(schemaProblem("export-options.schema.json", plain(json)).empty());
    const ExportOptionsRead back = exportOptionsFromJson(json);
    REQUIRE(back.status.ok());
    CHECK(back.options == options);

    const auto autoRead = exportOptionsFromJson(
        Json::parse(R"({"format": "plynth-export-options", "version": 6, "links": {"unreal": {"light_scale": "auto"}}})"));
    REQUIRE(autoRead.status.ok());
    CHECK_FALSE(engineLinkOptions(autoRead.options, kUnrealLinkId).lightScale.has_value());

    for (const char* value : {"0", "-1", "101", "\"bright\"", "true", "null"}) {
        INFO(value);
        const auto bad = exportOptionsFromJson(Json::parse(
            std::string(R"({"format": "plynth-export-options", "version": 6, "links": {"unreal": {"light_scale": )") + value + "}}}"));
        CHECK(bad.status.code == ErrorCode::BadFile);
        CHECK(bad.status.where == "/links/unreal/light_scale");
    }
}

TEST_CASE("a saved move of the removed dressing members is dropped when read", "[core][exportoptions]") {
    Json json = Json::parse(R"({"format": "plynth-export-options", "groups": {
        "added": [{"id": "group_1", "name": "Extras"}],
        "moves": [{"kind": "dressing", "id": "r1", "to": "group_1"}, {"kind": "slab", "id": null, "to": "group_1"}]}})");
    json["version"] = kExportOptionsVersion;
    const ExportOptionsRead read = exportOptionsFromJson(json);
    REQUIRE(read.status.ok());
    REQUIRE(read.options.groups.moves.size() == 1);
    CHECK(read.options.groups.moves[0].member.kind == "slab");
    CHECK(read.options.groups.moves[0].to == "group_1");
}

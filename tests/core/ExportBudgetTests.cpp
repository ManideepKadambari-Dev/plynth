#include "OlderFormats.h"
#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/ExportBudget.h>
#include <plynth/core/Project.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/commands/ExportBudgetCommands.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <functional>
#include <string>

using namespace plynth;
using plynth::test::schemaProblem;

namespace {

// Turns ordered JSON into the plain kind the validator takes.
nlohmann::json plain(const Json& j)
{
    return nlohmann::json::parse(j.dump());
}

// A budget with every number away from its default.
ExportBudget everyFieldBudget()
{
    ExportBudget b;
    b.materials = 24;
    b.textureSize = 4096;
    b.smallItemTextureSize = 512;
    b.buildingTriangles = 5000000;
    b.itemTriangles = 200000;
    return b;
}

// Checks a changed default budget, giving the status of checkExportBudget.
Status checkChanged(const std::function<void(ExportBudget&)>& change)
{
    ExportBudget b;
    change(b);
    return checkExportBudget(b);
}

// Reads project settings after changing the written JSON of a default project.
SettingsRead readChanged(const std::function<void(Json&)>& change)
{
    ProjectSettings settings;
    settings.name = "Budget";
    Json json = settingsToJson(settings);
    change(json);
    return settingsFromJson(json);
}

}

TEST_CASE("the default budget is the agreed one and passes its own check", "[core][budget]")
{
    const ExportBudget b;
    CHECK(b.materials == 16);
    CHECK_FALSE(b.textureSize.has_value());
    CHECK_FALSE(b.smallItemTextureSize.has_value());
    CHECK(b.buildingTriangles == 3000000);
    CHECK(b.itemTriangles == 150000);
    CHECK(checkExportBudget(b).ok());
    CHECK(checkExportBudget(everyFieldBudget()).ok());
}

TEST_CASE("checkExportBudget refuses every bad number with a sentence", "[core][budget]")
{
    const auto refused = [](const std::function<void(ExportBudget&)>& change) {
        const Status s = checkChanged(change);
        CHECK(s.code == ErrorCode::InvalidValue);
        CHECK_FALSE(s.message.empty());
        return s;
    };

    refused([](ExportBudget& b) { b.materials = 0; });
    refused([](ExportBudget& b) { b.materials = -3; });
    refused([](ExportBudget& b) { b.materials = 1001; });
    CHECK(checkChanged([](ExportBudget& b) { b.materials = 1; }).ok());
    CHECK(checkChanged([](ExportBudget& b) { b.materials = 1000; }).ok());

    refused([](ExportBudget& b) { b.textureSize = 1000; });
    refused([](ExportBudget& b) { b.textureSize = 64; });
    refused([](ExportBudget& b) { b.textureSize = 16384; });
    refused([](ExportBudget& b) { b.textureSize = 0; });
    refused([](ExportBudget& b) { b.textureSize = -2048; });
    CHECK(checkChanged([](ExportBudget& b) { b.textureSize = 8192; }).ok());
    CHECK(checkChanged([](ExportBudget& b) { b.textureSize = 128; b.smallItemTextureSize = 128; }).ok());

    refused([](ExportBudget& b) { b.smallItemTextureSize = 100; });
    refused([](ExportBudget& b) { b.smallItemTextureSize = 64; });
    refused([](ExportBudget& b) { b.smallItemTextureSize = 16384; });
    refused([](ExportBudget& b) { b.textureSize = 2048; b.smallItemTextureSize = 4096; });
    CHECK(checkChanged([](ExportBudget& b) { b.textureSize = 2048; b.smallItemTextureSize = b.textureSize; }).ok());
    // A cap left empty is full size, so a small item cap alone or a texture cap alone is fine.
    CHECK(checkChanged([](ExportBudget& b) { b.smallItemTextureSize = 4096; }).ok());
    CHECK(checkChanged([](ExportBudget& b) { b.textureSize = 512; }).ok());
    CHECK(checkChanged([](ExportBudget& b) { b.textureSize.reset(); b.smallItemTextureSize.reset(); }).ok());

    refused([](ExportBudget& b) { b.buildingTriangles = 999; });
    refused([](ExportBudget& b) { b.buildingTriangles = 1000000001LL; });
    refused([](ExportBudget& b) { b.buildingTriangles = -1; });
    CHECK(checkChanged([](ExportBudget& b) { b.buildingTriangles = 1000; b.itemTriangles = 100; }).ok());
    CHECK(checkChanged([](ExportBudget& b) { b.buildingTriangles = 1000000000LL; }).ok());

    refused([](ExportBudget& b) { b.itemTriangles = 99; });
    refused([](ExportBudget& b) { b.itemTriangles = b.buildingTriangles + 1; });
    CHECK(checkChanged([](ExportBudget& b) { b.itemTriangles = b.buildingTriangles; }).ok());
}

TEST_CASE("the budget round trips through project.json and matches the schema", "[core][json][budget]")
{
    ProjectSettings settings;
    settings.name = "Games";
    settings.budget = everyFieldBudget();
    const Json json = settingsToJson(settings);
    CHECK(json["version"] == 9);
    CHECK(json["budget"]["materials"] == 24);
    CHECK(json["budget"]["texture_size"] == 4096);
    CHECK(json["budget"]["small_item_texture_size"] == 512);
    CHECK(json["budget"]["building_triangles"] == 5000000);
    CHECK(json["budget"]["item_triangles"] == 200000);
    CHECK(schemaProblem("project.schema.json", plain(json)) == "");
    CHECK(schemaProblem("project.v7.schema.json", plain(json)) != "");

    const SettingsRead read = settingsFromJson(json);
    test::requireOk(read.status);
    CHECK(read.settings == settings);
    CHECK_FALSE(read.migrated);
    CHECK(settingsToJson(read.settings) == json);
}

TEST_CASE("the default budget is always written and matches the schema", "[core][json][budget]")
{
    ProjectSettings settings;
    settings.name = "Plain";
    const Json json = settingsToJson(settings);
    REQUIRE(json.contains("budget"));
    CHECK(json["budget"]["materials"] == 16);
    CHECK(json["budget"]["texture_size"].is_null());
    CHECK(json["budget"]["small_item_texture_size"].is_null());
    CHECK(json["budget"]["building_triangles"] == 3000000);
    CHECK(json["budget"]["item_triangles"] == 150000);
    CHECK(schemaProblem("project.schema.json", plain(json)) == "");
    const SettingsRead read = settingsFromJson(json);
    test::requireOk(read.status);
    CHECK(read.settings.budget == ExportBudget{});
}

TEST_CASE("texture caps of null are full size, and a saved cap is kept as the user's choice", "[core][json][budget]")
{
    const SettingsRead nulls = readChanged([](Json& j) {
        j["budget"]["texture_size"] = nullptr;
        j["budget"]["small_item_texture_size"] = nullptr;
    });
    test::requireOk(nulls.status);
    CHECK_FALSE(nulls.settings.budget.textureSize.has_value());
    CHECK_FALSE(nulls.settings.budget.smallItemTextureSize.has_value());

    const SettingsRead missing = readChanged([](Json& j) {
        j["budget"].erase("texture_size");
        j["budget"].erase("small_item_texture_size");
    });
    test::requireOk(missing.status);
    CHECK(missing.settings.budget == ExportBudget{});

    // The old caps stay as they are until the release migration turns them into full size.
    const SettingsRead old = readChanged([](Json& j) {
        j["budget"]["texture_size"] = 2048;
        j["budget"]["small_item_texture_size"] = 1024;
    });
    test::requireOk(old.status);
    CHECK(old.settings.budget.textureSize == 2048);
    CHECK(old.settings.budget.smallItemTextureSize == 1024);
    CHECK(settingsToJson(old.settings)["budget"]["texture_size"] == 2048);

    ProjectSettings onlySmall;
    onlySmall.name = "Small";
    onlySmall.budget.smallItemTextureSize = 512;
    const Json json = settingsToJson(onlySmall);
    CHECK(json["budget"]["texture_size"].is_null());
    CHECK(json["budget"]["small_item_texture_size"] == 512);
    CHECK(schemaProblem("project.schema.json", plain(json)) == "");
    const SettingsRead back = settingsFromJson(json);
    test::requireOk(back.status);
    CHECK(back.settings.budget == onlySmall.budget);
    CHECK(settingsToJson(back.settings) == json);
}

TEST_CASE("a format 8 project without budget reads the defaults", "[core][json][budget]")
{
    const SettingsRead read = readChanged([](Json& j) { j.erase("budget"); });
    test::requireOk(read.status);
    CHECK(read.settings.budget == ExportBudget{});
    CHECK_FALSE(read.migrated);
    CHECK(settingsToJson(read.settings).contains("budget"));

    const SettingsRead minimal = settingsFromJson(Json::parse(R"({"format":"plynth-project","version":8,"name":"A"})"));
    test::requireOk(minimal.status);
    CHECK(minimal.settings.budget == ExportBudget{});
}

TEST_CASE("missing budget fields keep their defaults", "[core][json][budget]")
{
    const SettingsRead read = readChanged([](Json& j) { j["budget"] = Json{{"materials", 20}}; });
    test::requireOk(read.status);
    ExportBudget expected;
    expected.materials = 20;
    CHECK(read.settings.budget == expected);
}

TEST_CASE("a bad budget in project.json is refused with its place", "[core][json][budget]")
{
    const auto refused = [](const std::function<void(Json&)>& change, const std::string& where) {
        const SettingsRead read = readChanged(change);
        CHECK(read.status.code == ErrorCode::BadFile);
        CHECK(read.status.where == where);
        CHECK_FALSE(read.status.message.empty());
    };

    refused([](Json& j) { j["budget"]["materials"] = 0; }, "/budget");
    refused([](Json& j) { j["budget"]["materials"] = 1001; }, "/budget");
    refused([](Json& j) { j["budget"]["materials"] = 4000000000LL; }, "/budget/materials");
    refused([](Json& j) { j["budget"]["materials"] = 16.5; }, "/budget/materials");
    refused([](Json& j) { j["budget"]["materials"] = "many"; }, "/budget/materials");
    refused([](Json& j) { j["budget"]["texture_size"] = 1000; }, "/budget");
    refused([](Json& j) { j["budget"]["texture_size"] = 4000000000LL; }, "/budget/texture_size");
    refused([](Json& j) { j["budget"]["texture_size"] = 2048; j["budget"]["small_item_texture_size"] = 4096; }, "/budget");
    refused([](Json& j) { j["budget"]["texture_size"] = "full"; }, "/budget/texture_size");
    refused([](Json& j) { j["budget"]["small_item_texture_size"] = -1; }, "/budget/small_item_texture_size");
    refused([](Json& j) { j["budget"]["building_triangles"] = 10; }, "/budget");
    refused([](Json& j) { j["budget"]["item_triangles"] = 3000001; }, "/budget");
    refused([](Json& j) { j["budget"]["item_triangles"] = 1.5; }, "/budget/item_triangles");
    refused([](Json& j) { j["budget"]["colour"] = 1; }, "/budget/colour");
    refused([](Json& j) { j["budget"] = 5; }, "/budget");

    Json bad = settingsToJson(ProjectSettings{});
    bad["budget"]["texture_size"] = 1000;
    CHECK(schemaProblem("project.schema.json", plain(bad)) != "");
    bad = settingsToJson(ProjectSettings{});
    bad["budget"].erase("item_triangles");
    CHECK(schemaProblem("project.schema.json", plain(bad)) != "");
    bad = settingsToJson(ProjectSettings{});
    bad["budget"]["extra"] = 1;
    CHECK(schemaProblem("project.schema.json", plain(bad)) != "");
}

TEST_CASE("a version 7 project opens at 8 with the default budget", "[core][json][budget][migrate]")
{
    ProjectSettings settings;
    settings.name = "Old";
    Json json = settingsToJson(settings);
    test::projectBackTo7(json);
    REQUIRE_FALSE(json.contains("budget"));
    CHECK(schemaProblem("project.v7.schema.json", plain(json)) == "");
    const SettingsRead read = settingsFromJson(json);
    test::requireOk(read.status);
    CHECK(read.fileVersion == 7);
    CHECK(read.migrated);
    CHECK(read.settings.budget == ExportBudget{});
    const Json upgraded = settingsToJson(read.settings);
    CHECK(upgraded["version"] == 9);
    CHECK(schemaProblem("project.schema.json", plain(upgraded)) == "");
}

TEST_CASE("the version 8 fixture carries its budget", "[core][json][budget]")
{
    const std::string text = test::readTextFile(std::filesystem::path(PLYNTH_FORMATS_DIR) / "project.v8.json");
    REQUIRE_FALSE(text.empty());
    CHECK(test::schemaProblemForText("project.v8.schema.json", text).empty());
    const SettingsRead read = settingsFromJson(Json::parse(text));
    test::requireOk(read.status);
    CHECK(read.settings.budget == everyFieldBudget());
}

TEST_CASE("a version 8 project with the old automatic caps opens at full size and keeps chosen caps", "[core][json][budget][migrate]")
{
    ProjectSettings settings;
    settings.name = "Old";
    Json json = settingsToJson(settings);
    json["version"] = 8;
    json["budget"]["texture_size"] = 2048;
    json["budget"]["small_item_texture_size"] = 1024;
    CHECK(schemaProblem("project.v8.schema.json", plain(json)) == "");
    const SettingsRead read = settingsFromJson(json);
    test::requireOk(read.status);
    CHECK(read.fileVersion == 8);
    CHECK(read.migrated);
    CHECK_FALSE(read.settings.budget.textureSize);
    CHECK_FALSE(read.settings.budget.smallItemTextureSize);
    const Json upgraded = settingsToJson(read.settings);
    CHECK(upgraded["version"] == 9);
    CHECK(upgraded["budget"]["texture_size"].is_null());
    CHECK(schemaProblem("project.schema.json", plain(upgraded)) == "");

    json["budget"]["texture_size"] = 4096;
    const SettingsRead chosen = settingsFromJson(json);
    test::requireOk(chosen.status);
    CHECK(chosen.settings.budget.textureSize == 4096);
    CHECK(chosen.settings.budget.smallItemTextureSize == 1024);
}

TEST_CASE("SetExportBudgetCommand replaces the budget and undoes", "[core][budget][command]")
{
    Project project = makeNewProject();
    const Project before = project;
    SetExportBudgetCommand command(everyFieldBudget());
    CHECK(command.name() == "Change game budget");
    CHECK(command.changes() == Change::Settings);

    test::requireOk(command.apply(project));
    CHECK(project.settings.budget == everyFieldBudget());
    CHECK(project.plan == before.plan);

    command.undo(project);
    CHECK(project == before);

    test::requireOk(command.apply(project));
    CHECK(project.settings.budget == everyFieldBudget());
}

TEST_CASE("SetExportBudgetCommand refuses a bad budget and changes nothing", "[core][budget][command]")
{
    Project project = makeNewProject();
    const Project before = project;
    ExportBudget bad;
    bad.textureSize = 3000;
    SetExportBudgetCommand command(bad);
    const Status s = command.apply(project);
    CHECK(s.code == ErrorCode::InvalidValue);
    CHECK(project == before);

    ExportBudget tooLargeSmall;
    tooLargeSmall.textureSize = 1024;
    tooLargeSmall.smallItemTextureSize = 2048;
    SetExportBudgetCommand second(tooLargeSmall);
    CHECK(second.apply(project).code == ErrorCode::InvalidValue);
    CHECK(project == before);
}

TEST_CASE("SetExportBudgetCommand undoes back to a budget that was not the default", "[core][budget][command]")
{
    Project project = makeNewProject();
    project.settings.budget = everyFieldBudget();
    ExportBudget other;
    other.materials = 8;
    SetExportBudgetCommand command(other);
    test::requireOk(command.apply(project));
    CHECK(project.settings.budget == other);
    command.undo(project);
    CHECK(project.settings.budget == everyFieldBudget());
}

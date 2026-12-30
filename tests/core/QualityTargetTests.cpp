#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/ExportBudgetReport.h>
#include <plynth/core/ExportJob.h>
#include <plynth/core/NewProject.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/QualityTargets.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;

namespace {

// The ids of every registered target, in list order.
std::vector<std::string> targetIds()
{
    std::vector<std::string> ids;
    for (const QualityTarget* target : allQualityTargets()) ids.push_back(target->id);
    return ids;
}

// A target that passes its check, to change one value of in a test.
QualityTarget goodTarget(const std::string& id)
{
    QualityTarget target;
    target.id = id;
    target.name = "Test target";
    return target;
}

// A written texture as the worker reports it.
ExportTextureOutput texture(const std::string& file, int width, int height, int sourceWidth, int sourceHeight)
{
    ExportTextureOutput t;
    t.file = file;
    t.width = width;
    t.height = height;
    t.sourceWidth = sourceWidth;
    t.sourceHeight = sourceHeight;
    t.bytes = 1000;
    return t;
}

}

TEST_CASE("the built in targets are listed full first and each passes its check", "[core][quality]")
{
    const std::vector<std::string> ids = targetIds();
    REQUIRE(ids.size() >= 4);
    CHECK(ids[0] == "full");
    CHECK(ids[1] == "pc_high");
    CHECK(ids[2] == "console");
    CHECK(ids[3] == "mobile");
    for (const QualityTarget* target : allQualityTargets()) {
        INFO(target->id);
        CHECK(checkQualityTarget(*target).ok());
        CHECK_FALSE(target->name.empty());
        CHECK_FALSE(target->description.empty());
    }
    CHECK(qualityTargetIdList().rfind("full, pc_high, console, mobile", 0) == 0);
    CHECK(findQualityTarget("nothing") == nullptr);
}

TEST_CASE("the full target keeps every texture and mesh at full detail and changes no export switch", "[core][quality][budget]")
{
    const QualityTarget* full = findQualityTarget(kFullQualityTarget);
    REQUIRE(full != nullptr);
    CHECK_FALSE(full->textureSize.has_value());
    CHECK_FALSE(full->smallItemTextureSize.has_value());
    CHECK_FALSE(full->packOrm);
    CHECK(qualityTargetBudget(*full) == ExportBudget{});

    ExportShaping shaping;
    applyQualityTarget(shaping, *full);
    CHECK(shaping == ExportShaping{});

    // No built in target caps 8K by default, and only the ones the user picks have caps at all.
    for (const QualityTarget* target : allQualityTargets()) {
        if (target->textureSize) {
            CHECK(target->id != "full");
        }
    }
    CHECK(findQualityTarget("pc_high")->textureSize == 8192);
}

TEST_CASE("the mobile target has its caps and turns Nanite off", "[core][quality][budget]")
{
    const QualityTarget* mobile = findQualityTarget("mobile");
    REQUIRE(mobile != nullptr);
    CHECK(mobile->textureSize == 1024);
    CHECK(mobile->smallItemTextureSize == 512);
    CHECK_FALSE(mobile->nanite);
    CHECK(mobile->packOrm);

    ExportShaping shaping;
    applyQualityTarget(shaping, *mobile);
    CHECK_FALSE(shaping.nanite);
    CHECK(shaping.packOrm);
    CHECK(shaping.lodCount == mobile->lodCount);

    // A shaping that already packs keeps packing under a target that does not.
    ExportShaping packed;
    packed.packOrm = true;
    applyQualityTarget(packed, *findQualityTarget("full"));
    CHECK(packed.packOrm);

    // An id this Plynth does not know leaves the shaping as it is.
    ProjectSettings settings;
    settings.qualityTarget = "future_target";
    ExportShaping untouched;
    applyProjectQualityTarget(untouched, settings);
    CHECK(untouched == ExportShaping{});
}

TEST_CASE("checkQualityTarget and the registry refuse bad and repeated targets", "[core][quality]")
{
    CHECK(checkQualityTarget(goodTarget("test_good")).ok());
    const auto refused = [](QualityTarget target) {
        const Status s = checkQualityTarget(target);
        CHECK(s.code == ErrorCode::InvalidValue);
        CHECK_FALSE(s.message.empty());
        CHECK_FALSE(registerQualityTarget(target));
    };
    refused(goodTarget("Bad Id"));
    refused(goodTarget(""));
    refused(goodTarget("9lives"));
    QualityTarget noName = goodTarget("test_no_name");
    noName.name.clear();
    refused(noName);
    QualityTarget badCap = goodTarget("test_bad_cap");
    badCap.textureSize = 3000;
    refused(badCap);
    QualityTarget smallAbove = goodTarget("test_small_above");
    smallAbove.textureSize = 1024;
    smallAbove.smallItemTextureSize = 2048;
    refused(smallAbove);
    QualityTarget lods = goodTarget("test_lods");
    lods.lodCount = kMaxLodCount + 1;
    refused(lods);
    QualityTarget collision = goodTarget("test_collision");
    collision.collision = "exact";
    refused(collision);
    QualityTarget extra = goodTarget("test_extra");
    extra.extras = {"Wind"};
    refused(extra);

    // A repeated id is dropped and the first one stays.
    QualityTarget again = goodTarget("mobile");
    again.name = "Another mobile";
    CHECK_FALSE(registerQualityTarget(again));
    CHECK(findQualityTarget("mobile")->name == "Mobile");
}

TEST_CASE("a new target is one registration away and is listed by its sort key", "[core][quality]")
{
    QualityTarget handheld = goodTarget("test_handheld");
    handheld.name = "Handheld";
    handheld.sortKey = 1000;
    handheld.textureSize = 2048;
    handheld.extras = {"wind_sway"};
    REQUIRE(registerQualityTarget(handheld));
    const std::vector<std::string> ids = targetIds();
    const auto at = [&](const std::string& id) { return std::find(ids.begin(), ids.end(), id) - ids.begin(); };
    CHECK(at("mobile") < at("test_handheld"));
    ExportShaping shaping;
    applyQualityTarget(shaping, *findQualityTarget("test_handheld"));
    CHECK(shaping.extras == std::vector<std::string>{"wind_sway"});
}

TEST_CASE("a target whose extras name atlas, trim_sheet or bake_wear switches them on, and the full target none", "[core][quality][sheets]")
{
    QualityTarget sheets = goodTarget("test_sheets");
    sheets.name = "Sheets";
    sheets.sortKey = 1001;
    sheets.extras = {"atlas", "bake_wear"};
    REQUIRE(registerQualityTarget(sheets));
    ExportShaping shaping;
    applyQualityTarget(shaping, *findQualityTarget("test_sheets"));
    CHECK(shaping.atlas);
    CHECK_FALSE(shaping.trimSheet);
    CHECK(shaping.bakeWear);

    ExportShaping already;
    already.trimSheet = true;
    applyQualityTarget(already, *findQualityTarget("full"));
    CHECK(already.trimSheet);
    CHECK_FALSE(already.atlas);
    CHECK_FALSE(already.bakeWear);
}

TEST_CASE("SetQualityTargetCommand writes the target's numbers into the budget and undoes", "[core][quality][budget][command]")
{
    Project project = makeNewProject();
    project.settings.budget.materials = 40;
    const Project before = project;
    SetQualityTargetCommand command("console");
    CHECK(command.name() == "Set quality target");
    CHECK(command.changes() == Change::Settings);

    requireOk(command.apply(project));
    CHECK(project.settings.qualityTarget == "console");
    CHECK(project.settings.budget == qualityTargetBudget(*findQualityTarget("console")));
    CHECK(project.settings.budget.textureSize == 4096);
    CHECK(project.plan == before.plan);

    command.undo(project);
    CHECK(project == before);

    // Back to full gives full size caps.
    requireOk(command.apply(project));
    SetQualityTargetCommand full("full");
    requireOk(full.apply(project));
    CHECK(project.settings.qualityTarget == "full");
    CHECK_FALSE(project.settings.budget.textureSize.has_value());
    full.undo(project);
    CHECK(project.settings.qualityTarget == "console");
}

TEST_CASE("SetQualityTargetCommand refuses an unknown target and changes nothing", "[core][quality][command]")
{
    Project project = makeNewProject();
    const Project before = project;
    SetQualityTargetCommand command("ultra");
    const Status s = command.apply(project);
    CHECK(s.code == ErrorCode::InvalidValue);
    CHECK(s.message.find("full, pc_high, console, mobile") != std::string::npos);
    CHECK(project == before);
}

TEST_CASE("a project with a target round trips and one without writes no target", "[core][quality][json]")
{
    Project project = makeNewProject();
    project.settings.name = "Targets";
    const Json plain = settingsToJson(project.settings);
    CHECK_FALSE(plain.contains("quality_target"));

    SetQualityTargetCommand command("mobile");
    requireOk(command.apply(project));
    const Json json = settingsToJson(project.settings);
    CHECK(json["quality_target"] == "mobile");
    CHECK(json["budget"]["texture_size"] == 1024);
    CHECK(schemaProblem("project.schema.json", nlohmann::json::parse(json.dump())).empty());
    const SettingsRead read = settingsFromJson(json);
    requireOk(read.status);
    CHECK(read.settings == project.settings);
}

TEST_CASE("a target in its JSON form", "[core][quality]")
{
    const Json full = qualityTargetToJson(*findQualityTarget("full"));
    CHECK(full["id"] == "full");
    CHECK(full["texture_size"].is_null());
    CHECK(full["small_item_texture_size"].is_null());
    CHECK(full["nanite"] == true);
    CHECK(full["pack_orm"] == false);
    CHECK(full["extras"].is_array());
    const Json mobile = qualityTargetToJson(*findQualityTarget("mobile"));
    CHECK(mobile["texture_size"] == 1024);
    CHECK(mobile["nanite"] == false);
    CHECK(mobile["collision"] == "simple");
}






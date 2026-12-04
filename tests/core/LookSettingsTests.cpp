#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/CommandStack.h>
#include <plynth/core/LookSettings.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/commands/LookSettingsCommands.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <limits>
#include <memory>
#include <string>

using namespace plynth;

namespace {

// Look settings with every field away from its default.
LookSettings everyField()
{
    LookSettings look;
    Weathering w;
    w.amount = 0.75;
    w.dirtHeight = 1.2;
    w.streaks = false;
    w.edgeWear = false;
    w.seed = 1234;
    look.weathering = w;
    look.bevel = 0.02;
    look.weightedNormals = true;
    look.tilingBreakup = true;
    return look;
}

// The status of checkLookSettings on default settings with weathering changed by a function.
template <typename Change>
Status checkWeathering(Change change)
{
    LookSettings look;
    Weathering w;
    change(w);
    look.weathering = w;
    return checkLookSettings(look, "/look");
}

// The build job of a small square project with the given look.
Json jobWithLook(const LookSettings& look, const std::string& tag)
{
    Project p = test::squareProjectWithWalls();
    p.settings.look = look;
    const BuildPlan plan = makeBuildPlan(p, {});
    test::TempDir tmp(tag);
    return makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
}

}

TEST_CASE("look settings take every value in range and refuse the rest with a place", "[core][look]")
{
    CHECK(checkLookSettings(LookSettings{}, "/look").ok());
    CHECK(checkLookSettings(everyField(), "/look").ok());
    CHECK(checkWeathering([](Weathering& w) { w.amount = kMinWeatheringAmount; }).ok());
    CHECK(checkWeathering([](Weathering& w) { w.amount = kMaxWeatheringAmount; }).ok());
    CHECK(checkWeathering([](Weathering& w) { w.dirtHeight = 0.0; }).ok());
    CHECK(checkWeathering([](Weathering& w) { w.dirtHeight = kMaxDirtHeight; }).ok());
    CHECK(checkWeathering([](Weathering& w) { w.seed = 0; }).ok());
    CHECK(checkWeathering([](Weathering& w) { w.seed = kMaxWeatheringSeed; }).ok());

    const Status low = checkWeathering([](Weathering& w) { w.amount = 0.01; });
    CHECK(low.code == ErrorCode::InvalidValue);
    CHECK(low.where == "/look/weathering/amount");
    CHECK(checkWeathering([](Weathering& w) { w.amount = 1.5; }).where == "/look/weathering/amount");
    CHECK(checkWeathering([](Weathering& w) { w.amount = std::numeric_limits<double>::quiet_NaN(); }).where ==
          "/look/weathering/amount");
    CHECK(checkWeathering([](Weathering& w) { w.dirtHeight = -0.1; }).where == "/look/weathering/dirt_height");
    CHECK(checkWeathering([](Weathering& w) { w.dirtHeight = 3.5; }).where == "/look/weathering/dirt_height");
    CHECK(checkWeathering([](Weathering& w) { w.seed = -1; }).where == "/look/weathering/seed");

    LookSettings bevel;
    bevel.bevel = kMinLookBevel;
    CHECK(checkLookSettings(bevel, "/look").ok());
    bevel.bevel = kMaxLookBevel;
    CHECK(checkLookSettings(bevel, "/look").ok());
    bevel.bevel = 0.001;
    CHECK(checkLookSettings(bevel, "/look").where == "/look/bevel");
    bevel.bevel = 0.06;
    CHECK(checkLookSettings(bevel, "/look").code == ErrorCode::InvalidValue);
    bevel.bevel = std::numeric_limits<double>::infinity();
    CHECK_FALSE(checkLookSettings(bevel, "").ok());
    CHECK(checkLookSettings(bevel, "").where.empty());
}

TEST_CASE("only weathering, bevel and weighted normals change the build", "[core][look]")
{
    CHECK_FALSE(lookChangesBuild(LookSettings{}));
    LookSettings breakup;
    breakup.tilingBreakup = true;
    CHECK_FALSE(lookChangesBuild(breakup));
    LookSettings weathered;
    weathered.weathering = Weathering{};
    CHECK(lookChangesBuild(weathered));
    LookSettings bevel;
    bevel.bevel = 0.01;
    CHECK(lookChangesBuild(bevel));
    LookSettings normals;
    normals.weightedNormals = true;
    CHECK(lookChangesBuild(normals));
}

TEST_CASE("setting the look is one undo step, refuses bad values and merges by key", "[core][look][command]")
{
    Project project = test::squareProjectWithWalls();
    CommandStack stack;
    test::requireOk(stack.push(std::make_unique<SetLookSettingsCommand>(everyField()), project));
    CHECK(project.settings.look == everyField());
    stack.undo(project);
    CHECK(project.settings.look == LookSettings{});
    test::requireOk(stack.redo(project));
    CHECK(project.settings.look == everyField());

    LookSettings bad = everyField();
    bad.bevel = 0.5;
    const Status refused = stack.push(std::make_unique<SetLookSettingsCommand>(bad), project);
    CHECK(refused.code == ErrorCode::InvalidValue);
    CHECK(refused.where == "/look/bevel");
    CHECK(project.settings.look == everyField());

    LookSettings first = everyField();
    first.bevel = 0.01;
    LookSettings second = everyField();
    second.bevel = 0.012;
    test::requireOk(stack.push(std::make_unique<SetLookSettingsCommand>(first, 7), project));
    bool merged = false;
    test::requireOk(stack.push(std::make_unique<SetLookSettingsCommand>(second, 7), project, &merged));
    CHECK(merged);
    CHECK(project.settings.look.bevel == 0.012);
    stack.undo(project);
    CHECK(project.settings.look == everyField());

    const SetLookSettingsCommand command(LookSettings{});
    CHECK(command.changes() == Change::Settings);
    CHECK(command.name() == "Change look settings");
}

TEST_CASE("project.json keeps every look field, the seed included, and fits the schema", "[core][look][project][json]")
{
    ProjectSettings settings = makeNewProject().settings;
    settings.look = everyField();
    const Json json = settingsToJson(settings);
    CHECK(json["look"]["weathering"]["seed"] == 1234);
    CHECK(json["look"]["bevel"] == 0.02);
    CHECK(json["look"]["tiling_breakup"] == true);
    INFO(test::schemaProblem("project.schema.json", nlohmann::json::parse(json.dump())));
    CHECK(test::schemaProblem("project.schema.json", nlohmann::json::parse(json.dump())).empty());
    const SettingsRead read = settingsFromJson(json);
    test::requireOk(read.status);
    CHECK(read.settings.look == everyField());
    CHECK(settingsToJson(read.settings).dump() == json.dump());

    // A weathering object without a seed reads the default seed.
    Json noSeed = json;
    noSeed["look"]["weathering"].erase("seed");
    const SettingsRead withoutSeed = settingsFromJson(noSeed);
    test::requireOk(withoutSeed.status);
    CHECK(withoutSeed.settings.look.weathering->seed == 1);

    for (const Json& seed : {Json(-1), Json(2.5), Json("7"), Json(4294967296LL)}) {
        Json bad = json;
        bad["look"]["weathering"]["seed"] = seed;
        const SettingsRead refused = settingsFromJson(bad);
        CHECK_FALSE(refused.status.ok());
    }
    Json badBevel = json;
    badBevel["look"]["bevel"] = 0.2;
    CHECK_FALSE(settingsFromJson(badBevel).status.ok());
    Json badAmount = json;
    badAmount["look"]["weathering"]["amount"] = 0.0;
    CHECK_FALSE(settingsFromJson(badAmount).status.ok());
}

TEST_CASE("the build job has no look for the defaults or tiling breakup alone", "[core][look][build][json]")
{
    const Json none = jobWithLook(LookSettings{}, "look-none");
    CHECK_FALSE(none["params"].contains("look"));
    LookSettings breakup;
    breakup.tilingBreakup = true;
    const Json job = jobWithLook(breakup, "look-none");
    CHECK_FALSE(job["params"].contains("look"));
    CHECK(job.dump() == none.dump());
}

TEST_CASE("the build job writes weathering with its seed, the bevel and weighted normals and fits the schema", "[core][look][build][json]")
{
    const Json job = jobWithLook(everyField(), "look-all");
    const Json& look = job["params"]["look"];
    CHECK(look["weathering"]["amount"] == 0.75);
    CHECK(look["weathering"]["dirt_height"] == 1.2);
    CHECK(look["weathering"]["streaks"] == false);
    CHECK(look["weathering"]["edge_wear"] == false);
    CHECK(look["weathering"]["seed"] == 1234);
    CHECK(look["bevel"] == 0.02);
    CHECK(look["weighted_normals"] == true);
    CHECK_FALSE(look.contains("tiling_breakup"));
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());

    LookSettings bevelOnly;
    bevelOnly.bevel = 0.004;
    const Json bevelJob = jobWithLook(bevelOnly, "look-bevel");
    CHECK(bevelJob["params"]["look"]["weathering"].is_null());
    CHECK(bevelJob["params"]["look"]["bevel"] == 0.004);
    CHECK(bevelJob["params"]["look"]["weighted_normals"] == false);
    // The build's own bevel setting stays as it is; Blender takes the look's width.
    CHECK(bevelJob["params"]["settings"]["bevel_width"] == kBuildBevelWidth);
}

#include "OlderFormats.h"
#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/Plan.h>
#include <plynth/core/Project.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/Status.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <functional>
#include <limits>
#include <string>

using namespace plynth;
using plynth::test::schemaProblem;

namespace {

constexpr double kInfinity = std::numeric_limits<double>::infinity();

// Turns ordered JSON into the plain kind the validator takes.
nlohmann::json plain(const Json& j)
{
    return nlohmann::json::parse(j.dump());
}

// The full plan with every plan format 9 field away from its default.
Plan everyFieldPlan()
{
    Plan plan = test::fullPlan();
    Floor& f1 = plan.floors[0];

    f1.openings[0].fit = OpeningFit::Repeat;
    f1.openings[0].trim.frame = true;
    f1.openings[0].trim.casing = false;
    f1.openings[0].trim.sill = true;
    f1.openings[0].trim.casingProfile = "rounded";
    f1.openings[0].depth = -0.15;
    f1.openings[1].fit = OpeningFit::LeafOnly;

    f1.items[0].materials = {{"Fabric", "oak_planks"}, {"Legs", "brushed_steel"}};
    f1.items[0].hiddenParts = {"cushion_a", "cushion_b"};

    Railing rail;
    rail.id = "rl1";
    rail.points = {{0.0, 0.0}, {3.0, 0.0}};
    rail.postAsset = "steel_post";
    rail.panelAsset = "glass_panel";
    f1.railings.push_back(rail);
    return plan;
}

// Checks a change to the full plan, giving the status of checkPlan.
Status checkChanged(const std::function<void(Plan&)>& change)
{
    Plan plan = everyFieldPlan();
    change(plan);
    return checkPlan(plan);
}

}

TEST_CASE("a plan with every format 9 field round trips and matches the schema", "[core][json][format9]")
{
    const Plan plan = everyFieldPlan();
    test::requirePlanValid(plan);
    const Json json = planToJson(plan);
    CHECK(json["version"] == 13);
    CHECK(schemaProblem("plan.schema.json", plain(json)) == "");
    CHECK(schemaProblem("plan.v8.schema.json", plain(json)) != "");

    const Json& opening = json["floors"][0]["openings"][0];
    CHECK(opening["fit"] == "repeat");
    CHECK(opening["trim"]["frame"] == true);
    CHECK(opening["trim"]["casing"] == false);
    CHECK(opening["trim"]["sill"] == true);
    CHECK(opening["trim"]["casing_profile"] == "rounded");
    CHECK(opening["depth"] == -0.15);
    CHECK(json["floors"][0]["items"][0]["materials"][1]["slot"] == "Legs");
    CHECK(json["floors"][0]["items"][0]["hidden_parts"][0] == "cushion_a");
    CHECK(json["floors"][0]["railings"][0]["post_asset"] == "steel_post");
    CHECK(json["floors"][0]["railings"][0]["panel_asset"] == "glass_panel");

    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(read.plan == plan);
    CHECK_FALSE(read.migrated);
    CHECK(planToJson(read.plan) == json);
}

TEST_CASE("every format 9 default is written and read", "[core][json][format9]")
{
    const Plan plan = test::fullPlan();
    const Opening& o = plan.floors[0].openings[0];
    CHECK(o.fit == OpeningFit::Stretch);
    CHECK_FALSE(o.trim.frame);
    CHECK_FALSE(o.trim.casing);
    CHECK_FALSE(o.trim.sill);
    CHECK_FALSE(o.trim.casingProfile);
    CHECK_FALSE(o.depth);
    CHECK(plan.floors[0].items[0].materials.empty());
    CHECK(plan.floors[0].items[0].hiddenParts.empty());

    const Json json = planToJson(plan);
    const Json& jo = json["floors"][0]["openings"][0];
    CHECK(jo["fit"] == "stretch");
    CHECK(jo["trim"] == Json{{"frame", nullptr}, {"casing", nullptr}, {"sill", nullptr}, {"casing_profile", nullptr}});
    CHECK(jo["depth"].is_null());
    CHECK(json["floors"][0]["items"][0]["materials"] == Json::array());
    CHECK(json["floors"][0]["items"][0]["hidden_parts"] == Json::array());
    CHECK(schemaProblem("plan.schema.json", plain(json)) == "");

    Json bare = json;
    for (Json& opening : bare["floors"][0]["openings"]) {
        for (const char* key : {"fit", "trim", "depth"}) opening.erase(key);
    }
    for (Json& item : bare["floors"][0]["items"]) {
        for (const char* key : {"materials", "hidden_parts"}) item.erase(key);
    }
    const PlanRead read = planFromJson(bare);
    test::requireOk(read.status);
    CHECK(read.plan == plan);

    Railing rail;
    CHECK_FALSE(rail.postAsset);
    CHECK_FALSE(rail.panelAsset);
}

TEST_CASE("a version 8 plan opens at 9 with the new defaults", "[core][json][format9][migrate]")
{
    Json json = planToJson(everyFieldPlan());
    test::planBackTo8(json);
    CHECK(schemaProblem("plan.v8.schema.json", plain(json)) == "");
    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(read.fileVersion == 8);
    CHECK(read.migrated);
    const Floor& floor = read.plan.floors[0];
    for (const Opening& o : floor.openings) {
        CHECK(o.fit == OpeningFit::Stretch);
        CHECK(o.trim == OpeningTrim{});
        CHECK_FALSE(o.depth);
    }
    for (const Item& it : floor.items) {
        CHECK(it.materials.empty());
        CHECK(it.hiddenParts.empty());
    }
    CHECK_FALSE(floor.railings[0].postAsset);
    CHECK_FALSE(floor.railings[0].panelAsset);
    const Json again = planToJson(read.plan);
    CHECK(again["version"] == 13);
    CHECK(schemaProblem("plan.schema.json", plain(again)) == "");

    Json newer = planToJson(everyFieldPlan());
    newer["version"] = 14;
    CHECK(planFromJson(newer).status.code == ErrorCode::UnsupportedVersion);
}

TEST_CASE("the format 9 migration keeps fields that are already there", "[core][json][format9][migrate]")
{
    Json json = planToJson(everyFieldPlan());
    json["version"] = 8;
    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(read.migrated);
    CHECK(read.plan == everyFieldPlan());
}

TEST_CASE("the schema refuses a bad format 9 field", "[core][json][format9]")
{
    const Json good = planToJson(everyFieldPlan());
    auto problem = [&](const std::function<void(Json&)>& change) {
        Json json = good;
        change(json);
        return schemaProblem("plan.schema.json", plain(json));
    };
    CHECK(problem([](Json&) {}) == "");
    CHECK(problem([](Json& j) { j["floors"][0]["openings"][0]["fit"] = "zoom"; }) != "");
    CHECK(problem([](Json& j) { j["floors"][0]["openings"][1]["fit"] = "repeat"; }) != "");
    CHECK(problem([](Json& j) { j["floors"][0]["openings"][0]["depth"] = 1.5; }) != "");
    CHECK(problem([](Json& j) { j["floors"][0]["openings"][0]["depth"] = -1.5; }) != "");
    CHECK(problem([](Json& j) { j["floors"][0]["openings"][0]["trim"]["extra"] = true; }) != "");
    CHECK(problem([](Json& j) { j["floors"][0]["openings"][0]["trim"]["frame"] = "yes"; }) != "");
    CHECK(problem([](Json& j) { j["floors"][0]["items"][0]["materials"][0]["slot"] = ""; }) != "");
    CHECK(problem([](Json& j) { j["floors"][0]["items"][0]["materials"][0]["material"] = "bad name"; }) != "");
    CHECK(problem([](Json& j) { j["floors"][0]["items"][0]["hidden_parts"] = Json::array({"a", "a"}); }) != "");
    CHECK(problem([](Json& j) { j["floors"][0]["railings"][0]["post_asset"] = "bad name"; }) != "");
}

TEST_CASE("every format 9 rule of the plan check refuses", "[core][json][format9]")
{
    CHECK(checkChanged([](Plan&) {}).ok());

    CHECK(checkChanged([](Plan& p) { p.floors[0].openings[0].fit = OpeningFit::KeepProportions; }).ok());
    CHECK(checkChanged([](Plan& p) { p.floors[0].openings[0].fit = OpeningFit::LeafOnly; }).ok());
    const Status repeatOnPlain = checkChanged([](Plan& p) { p.floors[0].openings[1].fit = OpeningFit::Repeat; });
    CHECK(repeatOnPlain.code == ErrorCode::InvalidValue);
    CHECK(repeatOnPlain.where == "/floors/0/openings/1/fit");
    CHECK(checkChanged([](Plan& p) {
              p.floors[0].openings[1].type = OpeningType::Door;
              p.floors[0].openings[1].fit = OpeningFit::Repeat;
          }).code == ErrorCode::InvalidValue);

    CHECK(checkChanged([](Plan& p) { p.floors[0].openings[0].depth = 1.0; }).ok());
    CHECK(checkChanged([](Plan& p) { p.floors[0].openings[0].depth = -1.0; }).ok());
    const Status deep = checkChanged([](Plan& p) { p.floors[0].openings[0].depth = 1.01; });
    CHECK(deep.code == ErrorCode::InvalidValue);
    CHECK(deep.where == "/floors/0/openings/0/depth");
    CHECK_FALSE(checkChanged([](Plan& p) { p.floors[0].openings[0].depth = -1.01; }).ok());
    CHECK_FALSE(checkChanged([](Plan& p) { p.floors[0].openings[0].depth = kInfinity; }).ok());
    CHECK_FALSE(checkChanged([](Plan& p) { p.floors[0].openings[0].depth = std::numeric_limits<double>::quiet_NaN(); }).ok());

    const Status profile = checkChanged([](Plan& p) { p.floors[0].openings[0].trim.casingProfile = "bad name"; });
    CHECK(profile.code == ErrorCode::InvalidValue);
    CHECK(profile.where == "/floors/0/openings/0/trim/casing_profile");

    const Status emptySlot = checkChanged([](Plan& p) { p.floors[0].items[0].materials[0].slot = ""; });
    CHECK(emptySlot.code == ErrorCode::InvalidValue);
    CHECK(emptySlot.where == "/floors/0/items/0/materials/0/slot");
    CHECK(checkChanged([](Plan& p) { p.floors[0].items[0].materials[0].slot = std::string(128, 'A'); }).ok());
    CHECK_FALSE(checkChanged([](Plan& p) { p.floors[0].items[0].materials[0].slot = std::string(129, 'a'); }).ok());
    CHECK_FALSE(checkChanged([](Plan& p) { p.floors[0].items[0].materials[0].slot = "Fab\nric"; }).ok());
    CHECK(checkChanged([](Plan& p) { p.floors[0].items[0].materials[0].slot = "Fabric (blue)"; }).ok());
    CHECK_FALSE(checkChanged([](Plan& p) { p.floors[0].items[0].materials[0].material = "bad name"; }).ok());
    CHECK_FALSE(checkChanged([](Plan& p) { p.floors[0].items[0].materials[0].material = ""; }).ok());
    CHECK_FALSE(checkChanged([](Plan& p) { std::swap(p.floors[0].items[0].materials[0], p.floors[0].items[0].materials[1]); }).ok());
    CHECK_FALSE(checkChanged([](Plan& p) { p.floors[0].items[0].materials[1].slot = "Fabric"; }).ok());

    CHECK_FALSE(checkChanged([](Plan& p) { p.floors[0].items[0].hiddenParts = {"b", "a"}; }).ok());
    CHECK_FALSE(checkChanged([](Plan& p) { p.floors[0].items[0].hiddenParts = {"a", "a"}; }).ok());
    CHECK_FALSE(checkChanged([](Plan& p) { p.floors[0].items[0].hiddenParts = {"bad name"}; }).ok());
    CHECK_FALSE(checkChanged([](Plan& p) { p.floors[0].items[0].hiddenParts = {""}; }).ok());

    const Status generator = checkChanged([](Plan& p) {
        Item& it = p.floors[0].items[0];
        it.asset.clear();
        it.generator = GeneratorUse{"column", {}};
    });
    CHECK(generator.code == ErrorCode::InvalidValue);
    CHECK(checkChanged([](Plan& p) {
              Item& it = p.floors[0].items[0];
              it.asset.clear();
              it.generator = GeneratorUse{"column", {}};
              it.materials.clear();
          }).code == ErrorCode::InvalidValue);
    CHECK(checkChanged([](Plan& p) {
              Item& it = p.floors[0].items[0];
              it.asset.clear();
              it.generator = GeneratorUse{"column", {}};
              it.materials.clear();
              it.hiddenParts.clear();
          }).ok());

    const Status post = checkChanged([](Plan& p) { p.floors[0].railings[0].postAsset = "bad name"; });
    CHECK(post.code == ErrorCode::InvalidValue);
    CHECK(post.where == "/floors/0/railings/0/post_asset");
    CHECK_FALSE(checkChanged([](Plan& p) { p.floors[0].railings[0].panelAsset = "bad name"; }).ok());
}

TEST_CASE("a file with a bad format 9 value is refused when read", "[core][json][format9]")
{
    const Json good = planToJson(everyFieldPlan());
    auto read = [&](const std::function<void(Json&)>& change) {
        Json json = good;
        change(json);
        return planFromJson(json).status;
    };
    CHECK(read([](Json&) {}).ok());
    CHECK(read([](Json& j) { j["floors"][0]["openings"][0]["fit"] = "zoom"; }).code == ErrorCode::BadFile);
    CHECK(read([](Json& j) { j["floors"][0]["openings"][0]["fit"] = 3; }).code == ErrorCode::BadFile);
    CHECK(read([](Json& j) { j["floors"][0]["openings"][0]["trim"]["frame"] = "yes"; }).code == ErrorCode::BadFile);
    CHECK(read([](Json& j) { j["floors"][0]["openings"][0]["trim"]["extra"] = true; }).code == ErrorCode::BadFile);
    CHECK(read([](Json& j) { j["floors"][0]["openings"][0]["depth"] = "deep"; }).code == ErrorCode::BadFile);
    CHECK(read([](Json& j) { j["floors"][0]["openings"][0]["depth"] = 2.0; }).code == ErrorCode::BadFile);
    CHECK(read([](Json& j) { j["floors"][0]["openings"][1]["fit"] = "repeat"; }).code == ErrorCode::BadFile);
    CHECK(read([](Json& j) { j["floors"][0]["items"][0]["materials"] = "oak"; }).code == ErrorCode::BadFile);
    CHECK(read([](Json& j) { j["floors"][0]["items"][0]["materials"][0].erase("slot"); }).code == ErrorCode::BadFile);
    CHECK(read([](Json& j) { j["floors"][0]["items"][0]["materials"][0]["extra"] = 1; }).code == ErrorCode::BadFile);
    CHECK(read([](Json& j) { j["floors"][0]["items"][0]["hidden_parts"] = Json::array({1}); }).code == ErrorCode::BadFile);
    CHECK(read([](Json& j) { j["floors"][0]["items"][0]["hidden_parts"] = Json::array({"b", "a"}); }).code == ErrorCode::BadFile);
    CHECK(read([](Json& j) { j["floors"][0]["railings"][0]["post_asset"] = 5; }).code == ErrorCode::BadFile);
}

TEST_CASE("opening fit names", "[core][format9]")
{
    for (const OpeningFit fit : {OpeningFit::Stretch, OpeningFit::KeepProportions, OpeningFit::Repeat, OpeningFit::LeafOnly}) {
        const auto back = openingFitFromName(openingFitName(fit));
        REQUIRE(back);
        CHECK(*back == fit);
    }
    CHECK(openingFitName(OpeningFit::Stretch) == "stretch");
    CHECK(openingFitName(OpeningFit::KeepProportions) == "keep_proportions");
    CHECK(openingFitName(OpeningFit::Repeat) == "repeat");
    CHECK(openingFitName(OpeningFit::LeafOnly) == "leaf_only");
    CHECK_FALSE(openingFitFromName("Stretch"));
    CHECK_FALSE(openingFitFromName(""));
    CHECK_FALSE(openingFitFromName("fit"));
}

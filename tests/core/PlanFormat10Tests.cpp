#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/Plan.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/StairCores.h>
#include <plynth/core/Status.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <string>

using namespace plynth;
using plynth::test::schemaProblem;

namespace {

// Turns ordered JSON into the plain kind the validator takes.
nlohmann::json plain(const Json& j)
{
    return nlohmann::json::parse(j.dump());
}

// The full plan with a stair core and a flat, the two things plan format 10 added.
Plan planWithCoreAndFlat()
{
    Plan plan = test::fullPlan();
    StairCore core;
    core.id = "sk1";
    core.outline = rectangleOutline(6.0, 0.0, 3.0, 3.0);
    core.fromFloor = plan.floors[0].id;
    core.toFloor = plan.floors[0].id;
    core.doorEdge = 2;
    plan.stairCores.push_back(core);
    plan.floors[0].flats.push_back(Flat{"fa1", "Flat A", {}, std::nullopt});
    Floor top;
    top.id = "f3";
    top.name = "Floor 3";
    plan.floors.push_back(top);
    Stair stair;
    stair.id = "s1";
    stair.x = 1.0;
    stair.y = 1.0;
    stair.toFloor = "f3";
    stair.landingStart = 1.0;
    stair.landingEnd = 1.2;
    plan.floors[0].stairs.push_back(stair);
    return plan;
}

}

TEST_CASE("a plan with a stair core and a flat is written as the current version and matches the schema", "[core][json][format10]")
{
    const Plan plan = planWithCoreAndFlat();
    const Json json = planToJson(plan);
    CHECK(json["version"] == 12);
    CHECK(json.contains("stair_cores"));
    CHECK(json["floors"][0].contains("flats"));
    CHECK(json["floors"][0]["stairs"][0]["to_floor"] == "f3");
    CHECK(json["floors"][0]["stairs"][0]["landing_start"] == 1.0);
    CHECK(json["floors"][0]["stairs"][0]["landing_end"] == 1.2);
    CHECK(schemaProblem("plan.schema.json", plain(json)) == "");
    CHECK(schemaProblem("plan.v9.schema.json", plain(json)) != "");

    const PlanRead read = planFromJson(Json::parse(json.dump(2)));
    test::requireOk(read.status);
    CHECK(read.plan == plan);
    CHECK(read.fileVersion == 12);
    CHECK_FALSE(read.migrated);
}

TEST_CASE("a plan without cores and flats writes neither key", "[core][json][format10]")
{
    const Json json = planToJson(test::fullPlan());
    CHECK(json["version"] == 12);
    CHECK_FALSE(json.contains("stair_cores"));
    for (const Json& floor : json["floors"]) CHECK_FALSE(floor.contains("flats"));
    CHECK(schemaProblem("plan.schema.json", plain(json)) == "");
}

TEST_CASE("a version 9 plan opens with no cores and no flats and is written as the current version", "[core][json][format10][migrate]")
{
    Json json = planToJson(test::fullPlan());
    json["version"] = 9;
    CHECK(schemaProblem("plan.v9.schema.json", plain(json)) == "");

    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(read.fileVersion == 9);
    CHECK(read.migrated);
    CHECK(read.plan == test::fullPlan());
    CHECK(read.plan.stairCores.empty());
    for (const Floor& floor : read.plan.floors) CHECK(floor.flats.empty());

    const Json again = planToJson(read.plan);
    CHECK(again["version"] == 12);
    CHECK(schemaProblem("plan.schema.json", plain(again)) == "");

    Json newer = planToJson(test::fullPlan());
    newer["version"] = 13;
    CHECK(planFromJson(newer).status.code == ErrorCode::UnsupportedVersion);
}

TEST_CASE("the step from 9 to 10 adds nothing", "[core][json][format10][migrate]")
{
    const auto steps = planMigrations();
    REQUIRE(steps.size() == 10);
    CHECK(steps[8].fromVersion == 9);
    Json json = Json::parse(R"({"format":"plynth-plan","version":9,"floors":[{"id":"f1"}]})");
    const Json before = json;
    test::requireOk(steps[8].step(json));
    CHECK(json == before);
}

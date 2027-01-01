#include <plynth/core/LiveLink.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

using namespace plynth;
using Catch::Approx;

namespace {

// A chair at a place on the plan.
Item chair(const Id& id, double x, double y)
{
    Item item;
    item.id = id;
    item.asset = "chair";
    item.x = x;
    item.y = y;
    item.size = {0.5, 0.5, 1.0};
    return item;
}

// A sent building: a floor with one chair and one lamp, each chair one mesh that stands where the chair is.
LiveBase sentBase()
{
    LiveBase base;
    base.jobId = "link-1";
    base.contentPath = "/Game/Plynth/House";
    Floor floor;
    floor.id = "f1";
    floor.items.push_back(chair("c1", 2.0, 1.0));
    LightMarker lamp;
    lamp.id = "l1";
    lamp.x = 1.0;
    lamp.y = 1.0;
    lamp.z = 2.5;
    floor.lights.push_back(lamp);
    base.plan.floors.push_back(floor);
    base.parts["c1"].push_back({"SM_chair", {1, 0, 0, 2, 0, 1, 0, -1, 0, 0, 1, 0, 0, 0, 0, 1}});
    AssemblyTransform at;
    at.location = {1.0, -1.0, 2.5};
    base.lights["l1"].push_back({"Light_l1", at});
    return base;
}

}

TEST_CASE("A plan like the one sent has nothing to show live", "[live]")
{
    const LiveBase base = sentBase();
    const LiveChange change = liveChange(base, base.plan);
    CHECK(change.empty());
    CHECK_FALSE(change.needsBuild);
}

TEST_CASE("A moved and turned item goes live from where it was sent", "[live]")
{
    const LiveBase base = sentBase();
    Plan plan = base.plan;
    plan.floors[0].items[0].x = 3.0;
    plan.floors[0].items[0].rotation = 90.0;
    const LiveChange change = liveChange(base, plan);
    CHECK_FALSE(change.needsBuild);
    REQUIRE(change.parts.size() == 1);
    CHECK(change.parts[0].mesh == "SM_chair");
    CHECK(change.parts[0].from.location.x == Approx(2.0));
    REQUIRE(change.parts[0].to);
    CHECK(change.parts[0].to->location.x == Approx(3.0));
    CHECK(change.parts[0].to->location.y == Approx(-1.0));
    CHECK(change.parts[0].to->rotationZDegrees == Approx(270.0));
}

TEST_CASE("A moved light goes live and a removed item is taken out", "[live]")
{
    const LiveBase base = sentBase();
    Plan plan = base.plan;
    plan.floors[0].lights[0].y = 2.0;
    plan.floors[0].items.clear();
    const LiveChange change = liveChange(base, plan);
    CHECK_FALSE(change.needsBuild);
    REQUIRE(change.lights.size() == 1);
    REQUIRE(change.lights[0].to);
    CHECK(change.lights[0].to->location.y == Approx(-2.0));
    REQUIRE(change.parts.size() == 1);
    CHECK_FALSE(change.parts[0].to);
}

TEST_CASE("The same asset placed again is a copy, a new asset waits for a build", "[live]")
{
    const LiveBase base = sentBase();
    Plan plan = base.plan;
    plan.floors[0].items.push_back(chair("c2", 5.0, 1.0));
    LiveChange change = liveChange(base, plan);
    CHECK_FALSE(change.needsBuild);
    REQUIRE(change.copies.size() == 1);
    CHECK(change.copies[0].to.location.x == Approx(5.0));

    plan.floors[0].items.back().asset = "sofa";
    change = liveChange(base, plan);
    CHECK(change.needsBuild);
    CHECK(change.copies.empty());
}

TEST_CASE("A change of the building itself waits for a build while the furniture still moves", "[live]")
{
    const LiveBase base = sentBase();
    Plan plan = base.plan;
    plan.floors[0].ceilingHeight += 0.2;
    plan.floors[0].items[0].x = 2.5;
    const LiveChange change = liveChange(base, plan);
    CHECK(change.needsBuild);
    CHECK(change.parts.size() == 1);

    plan = base.plan;
    plan.floors[0].items[0].size.width = 0.8;
    CHECK(liveChange(base, plan).needsBuild);
}

TEST_CASE("The live message names the send it starts from", "[live]")
{
    const LiveBase base = sentBase();
    Plan plan = base.plan;
    plan.floors[0].items.clear();
    const auto json = nlohmann::json::parse(liveChangeJson(liveChange(base, plan)));
    CHECK(json["format"] == "plynth-live");
    CHECK(json["base_job"] == "link-1");
    REQUIRE(json["parts"].size() == 1);
    CHECK(json["parts"][0]["to"].is_null());
    CHECK(json["parts"][0]["from"].contains("rotation_z_degrees"));
}

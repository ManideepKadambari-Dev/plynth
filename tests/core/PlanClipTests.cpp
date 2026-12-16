#include "ObjectFixtures.h"
#include "SchemaSupport.h"

#include <plynth/core/PlanClip.h>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;

namespace {

std::vector<Id> idsOf(const std::vector<Point>& list)
{
    std::vector<Id> out;
    for (const Point& p : list) out.push_back(p.id);
    return out;
}

std::vector<Id> idsOf(const std::vector<Wall>& list)
{
    std::vector<Id> out;
    for (const Wall& w : list) out.push_back(w.id);
    return out;
}

// The clip of the named objects, which must work.
PlanClip copyOk(const Plan& plan, const std::vector<Id>& ids)
{
    ClipBuild build = copyObjects(plan, ids);
    requireOk(build.status);
    requirePlanValid(build.clip.plan);
    return build.clip;
}

nlohmann::json plainJson(const Json& j)
{
    return nlohmann::json::parse(j.dump());
}

}

TEST_CASE("a wall brings its two points", "[core][clip]") {
    const Project p = objectsProject();
    const PlanClip clip = copyOk(p.plan, {"w1"});
    REQUIRE(clip.fromFloor == "f1");
    REQUIRE(clip.plan.floors.size() == 1);
    const Floor& f = clip.plan.floors[0];
    REQUIRE(f.id == "f1");
    REQUIRE(idsOf(f.walls) == std::vector<Id>{"w1"});
    REQUIRE(idsOf(f.points) == std::vector<Id>{"p1", "p5"});
    REQUIRE(clip.anchors.empty());
    REQUIRE(f.openings.empty());
}

TEST_CASE("a room brings its walls and their points", "[core][clip]") {
    const Project p = objectsProject();
    const PlanClip clip = copyOk(p.plan, {"r1"});
    const Floor& f = clip.plan.floors[0];
    REQUIRE(idsOf(f.walls) == std::vector<Id>{"w1", "w5", "w6", "w7"});
    REQUIRE(idsOf(f.points) == std::vector<Id>{"p1", "p4", "p5", "p6"});
    REQUIRE(f.rooms.size() == 1);
    REQUIRE(f.rooms[0].id == "r1");
    REQUIRE(clip.anchors.empty());
}

TEST_CASE("an opening copied alone anchors its wall", "[core][clip]") {
    const Project p = objectsProject();
    const PlanClip clip = copyOk(p.plan, {"o1"});
    const Floor& f = clip.plan.floors[0];
    REQUIRE(f.openings.size() == 1);
    REQUIRE(idsOf(f.walls) == std::vector<Id>{"w1"});
    REQUIRE(clip.anchors == std::vector<Id>{"p1", "p5", "w1"});
}

TEST_CASE("an opening copied with its wall anchors nothing", "[core][clip]") {
    const Project p = objectsProject();
    const PlanClip clip = copyOk(p.plan, {"o1", "w1"});
    REQUIRE(clip.anchors.empty());
    REQUIRE(clip.plan.floors[0].openings.size() == 1);
}

TEST_CASE("an item loses a room and a lower item that were not copied", "[core][clip]") {
    const Project p = objectsProject();
    const PlanClip lampOnly = copyOk(p.plan, {"i2"});
    const Item& lamp = lampOnly.plan.floors[0].items[0];
    REQUIRE_FALSE(lamp.room.has_value());
    REQUIRE_FALSE(lamp.on.has_value());

    const PlanClip both = copyOk(p.plan, {"i1", "i2"});
    REQUIRE(both.plan.floors[0].items.size() == 2);
    REQUIRE_FALSE(both.plan.floors[0].items[0].room.has_value());
    REQUIRE(both.plan.floors[0].items[1].on == std::optional<Id>("i1"));

    const PlanClip withRoom = copyOk(p.plan, {"r1", "i1"});
    REQUIRE(withRoom.plan.floors[0].items[0].room == std::optional<Id>("r1"));
}

TEST_CASE("a light loses a room that was not copied", "[core][clip]") {
    const Project p = objectsProject();
    const PlanClip clip = copyOk(p.plan, {"l1"});
    REQUIRE(clip.plan.floors[0].lights.size() == 1);
    REQUIRE_FALSE(clip.plan.floors[0].lights[0].room.has_value());
}

TEST_CASE("a wall item anchors its wall", "[core][clip]") {
    Project p = objectsProject();
    Floor& f = p.plan.floors[0];
    Item tv;
    tv.id = "i7";
    tv.asset = "tv";
    tv.size = {0.8, 0.05, 0.5};
    tv.z = 1.2;
    const ItemPose pose = wallItemPose(f, *findWall(f, "w1"), WallSide::Right, 1.0, tv.size);
    requireOk(pose.status);
    tv.x = pose.position.x;
    tv.y = pose.position.y;
    tv.rotation = pose.rotation;
    tv.wall = "w1";
    f.items.push_back(tv);
    const PlanClip clip = copyOk(p.plan, {"i7"});
    REQUIRE(clip.anchors == std::vector<Id>{"p1", "p5", "w1"});
    REQUIRE(clip.plan.floors[0].items[0].wall == std::optional<Id>("w1"));
}

TEST_CASE("site objects are copied with any floor, a gate with its fence", "[core][clip]") {
    const Project p = objectsProject();
    const PlanClip lawn = copyOk(p.plan, {"ss1"});
    REQUIRE(lawn.fromFloor == "f1");
    REQUIRE(lawn.plan.site.surfaces.size() == 1);
    REQUIRE(lawn.plan.site.boundaries.empty());
    REQUIRE(lawn.plan.floors[0].walls.empty());

    const PlanClip gate = copyOk(p.plan, {"g1"});
    REQUIRE(gate.plan.site.boundaries.size() == 1);
    REQUIRE(gate.plan.site.boundaries[0].id == "sb1");
    REQUIRE(gate.plan.site.boundaries[0].gates.size() == 1);

    const PlanClip mixed = copyOk(p.plan, {"w1", "ss1"});
    REQUIRE(mixed.plan.floors[0].walls.size() == 1);
    REQUIRE(mixed.plan.site.surfaces.size() == 1);
}

TEST_CASE("copying never changes the plan", "[core][clip]") {
    const Project p = objectsProject();
    const Project before = p;
    copyOk(p.plan, {"r1", "i1", "o1", "ss1"});
    REQUIRE(p == before);
}

TEST_CASE("copy refuses an empty list, an unknown id and two floors", "[core][clip]") {
    Project p = objectsProject();
    addSecondFloor(p);
    addPoint(p.plan.floors[1], "p20", 1.0, 1.0);

    const ClipBuild none = copyObjects(p.plan, std::vector<Id>{});
    REQUIRE(none.status.code == ErrorCode::InvalidValue);
    const ClipBuild unknown = copyObjects(p.plan, std::vector<Id>{"w1", "zzz"});
    REQUIRE(unknown.status.code == ErrorCode::NotFound);
    const ClipBuild twoFloors = copyObjects(p.plan, std::vector<Id>{"w1", "p20"});
    REQUIRE(twoFloors.status.code == ErrorCode::InvalidValue);
    const ClipBuild upstairs = copyObjects(p.plan, std::vector<Id>{"p20"});
    REQUIRE(upstairs.status.ok());
    REQUIRE(upstairs.clip.fromFloor == "f2");
}

TEST_CASE("a clip survives its file form", "[core][clip]") {
    const Project p = objectsProject();
    const PlanClip clip = copyOk(p.plan, {"o1", "r1", "i1", "i2", "ss1"});
    const Json json = clipToJson(clip);
    REQUIRE(json["format"] == "plynth-clip");
    REQUIRE(json["version"] == 1);
    REQUIRE(json["from_floor"] == "f1");
    REQUIRE(json["plan"].is_object());
    REQUIRE(schemaProblem("clip.schema.json", plainJson(json)).empty());

    const ClipRead read = clipFromJson(json);
    requireOk(read.status);
    REQUIRE(read.clip.fromFloor == clip.fromFloor);
    REQUIRE(read.clip.anchors == clip.anchors);
    REQUIRE(clipToJson(read.clip) == json);

    const ClipRead viaText = clipFromJson(Json::parse(json.dump(2)));
    requireOk(viaText.status);
    REQUIRE(clipToJson(viaText.clip) == json);
}

TEST_CASE("a clip with anchors keeps them through its file form", "[core][clip]") {
    const Project p = objectsProject();
    const PlanClip clip = copyOk(p.plan, {"o1"});
    const ClipRead read = clipFromJson(clipToJson(clip));
    requireOk(read.status);
    REQUIRE(read.clip.anchors == std::vector<Id>{"p1", "p5", "w1"});
}

TEST_CASE("a newer clip is refused", "[core][clip]") {
    const Project p = objectsProject();
    Json json = clipToJson(copyOk(p.plan, {"w1"}));
    json["version"] = 2;
    const ClipRead read = clipFromJson(json);
    REQUIRE(read.status.code == ErrorCode::UnsupportedVersion);

    Json newerPlan = clipToJson(copyOk(p.plan, {"w1"}));
    newerPlan["plan"]["version"] = 99;
    REQUIRE(clipFromJson(newerPlan).status.code == ErrorCode::UnsupportedVersion);
}

TEST_CASE("something that is not a clip is refused", "[core][clip]") {
    const Project p = objectsProject();
    REQUIRE(clipFromJson(Json::array()).status.code == ErrorCode::BadFile);
    REQUIRE(clipFromJson(Json::parse(R"({"format": "plynth-plan", "version": 1})")).status.code == ErrorCode::BadFile);

    Json extra = clipToJson(copyOk(p.plan, {"w1"}));
    extra["colour"] = "red";
    REQUIRE(clipFromJson(extra).status.code == ErrorCode::BadFile);

    Json noPlan = clipToJson(copyOk(p.plan, {"w1"}));
    noPlan.erase("plan");
    REQUIRE(clipFromJson(noPlan).status.code == ErrorCode::BadFile);

    Json wrongAnchor = clipToJson(copyOk(p.plan, {"w1"}));
    wrongAnchor["anchors"].push_back("nothing_here");
    REQUIRE(clipFromJson(wrongAnchor).status.code == ErrorCode::BadFile);
}

TEST_CASE("an older plan format inside a clip is migrated", "[core][clip]") {
    const Project p = objectsProject();
    const PlanClip clip = copyOk(p.plan, {"w1"});
    Json json = clipToJson(clip);
    json["plan"]["version"] = 17;
    const ClipRead read = clipFromJson(json);
    requireOk(read.status);
    REQUIRE(read.clip.plan == clip.plan);
}

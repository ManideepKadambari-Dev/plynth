#include "MaterialCatalogSupport.h"
#include "MaterialFixtures.h"

#include <plynth/core/LiveLink.h>
#include <plynth/core/MaterialSlots.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/ProjectJson.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <string>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// A living room and a bedroom side by side, each with its own walls material.
Project twoRooms()
{
    Project project = splitRoomProject();
    project.settings.name = "House";
    Floor& floor = project.plan.floors[0];
    floor.rooms[0].type = "living";
    floor.rooms[0].wallMaterial = "white";
    floor.rooms[1].type = "bedroom";
    floor.rooms[1].wallMaterial = "white";
    return project;
}

// A look a send wrote, with a square tile.
LiveLook look(const std::string& id, double tile, const std::string& blend = "opaque")
{
    LiveLook out;
    out.entry = nlohmann::ordered_json{{"key", "Other"}, {"name", "Other"}, {"material", id}, {"blend", blend}}.dump();
    out.tile = {tile, tile};
    out.placement = "none";
    return out;
}

// What a full send of a project kept, with the slots worked out from it.
LiveBase sentBase(const Project& project)
{
    LiveBase base;
    base.jobId = "link-1";
    base.contentPath = "/Game/Plynth/House";
    base.plan = project.plan;
    base.settings = settingsToJson(project.settings).dump();
    base.paint.slotList = liveSlots(project);
    base.paint.shown = {{"Living_Wall", "white"}, {"Bedroom_Wall", "white"}};
    base.paint.looks = {{"white", look("white", 1.0)}, {"brick", look("brick", 2.0)}, {"glass", look("glass", 1.0, "translucent")}};
    return base;
}

// The whole difference between a project and what was sent.
LiveChange changeOf(const LiveBase& base, const Project& project)
{
    LiveChange change = liveChange(base, project.plan);
    livePaint(base, project, change);
    return change;
}

// The slot of a name, or null.
const LiveSlot* slotOf(const std::vector<LiveSlot>& slots, const std::string& key)
{
    const auto found = std::find_if(slots.begin(), slots.end(), [&](const LiveSlot& slot) { return slot.key == key; });
    return found == slots.end() ? nullptr : &*found;
}

}

TEST_CASE("Each room's slots follow the room's own materials", "[live][paint]")
{
    const Project project = twoRooms();
    const std::vector<LiveSlot> slots = liveSlots(project);
    const LiveSlot* walls = slotOf(slots, "Living_Wall");
    REQUIRE(walls);
    CHECK_FALSE(walls->mixed);
    CHECK(walls->sources == std::vector<std::string>{"room_wall:r1"});
    const LiveSlot* floor = slotOf(slots, "Bedroom_Floor");
    REQUIRE(floor);
    CHECK(std::count(floor->sources.begin(), floor->sources.end(), "room_floor:r2") == 1);
    const LiveSlot* outside = slotOf(slots, std::string(kExteriorWallSlot));
    REQUIRE(outside);
    CHECK(std::count(outside->sources.begin(), outside->sources.end(), "wall_outside:w1") == 1);

    Project varied = project;
    varied.settings.variation.seed = 7;
    CHECK(liveSlots(varied).empty());
}

TEST_CASE("A painted room goes live with the tile sizes, and undo leaves nothing", "[live][paint]")
{
    Project project = twoRooms();
    const LiveBase base = sentBase(project);
    LiveChange change = changeOf(base, project);
    CHECK(change.empty());
    CHECK_FALSE(change.needsBuild);

    project.plan.floors[0].rooms[0].wallMaterial = "brick";
    change = changeOf(base, project);
    REQUIRE(change.paint.size() == 1);
    CHECK(change.paint[0].slot == "Living_Wall");
    CHECK(change.paint[0].material == "brick");
    CHECK(change.paint[0].sentTile.width == 1.0);
    CHECK(change.paint[0].tile.width == 2.0);
    CHECK(change.needsBuild);
    CHECK(change.onlyFar);

    const auto json = nlohmann::json::parse(liveChangeJson(change));
    REQUIRE(json["paint"].size() == 1);
    CHECK(json["paint"][0]["entry"]["key"] == "Living_Wall");
    CHECK(json["paint"][0]["entry"]["name"] == "Living_Wall");
    CHECK(json["paint"][0]["entry"]["material"] == "brick");
    CHECK(json["paint"][0]["sent_tile"] == nlohmann::json::array({1.0, 1.0}));

    project.plan.floors[0].rooms[0].wallMaterial = "white";
    change = changeOf(base, project);
    CHECK(change.empty());
    CHECK_FALSE(change.needsBuild);
}

TEST_CASE("Paint goes live beside another change", "[live][paint]")
{
    Project project = twoRooms();
    LightMarker lamp;
    lamp.id = "l1";
    lamp.x = 1.0;
    lamp.y = 1.0;
    lamp.z = 2.5;
    project.plan.floors[0].lights.push_back(lamp);
    LiveBase base = sentBase(project);
    AssemblyTransform at;
    at.location = {1.0, -1.0, 2.5};
    base.lights["l1"].push_back({"Light_l1", at});

    project.plan.floors[0].lights[0].y = 2.0;
    project.plan.floors[0].rooms[0].wallMaterial = "brick";
    LiveChange change = changeOf(base, project);
    CHECK(change.lights.size() == 1);
    CHECK(change.paint.size() == 1);
    CHECK(change.onlyFar);

    project.plan.floors[0].ceilingHeight += 0.2;
    change = changeOf(base, project);
    CHECK(change.paint.size() == 1);
    CHECK_FALSE(change.onlyFar);
}

TEST_CASE("Paint that is not certain waits for a build", "[live][paint]")
{
    Project project = twoRooms();
    LiveBase base = sentBase(project);
    Room& living = project.plan.floors[0].rooms[0];
    const auto waits = [&] {
        const LiveChange change = changeOf(base, project);
        return change.paint.empty() && change.needsBuild && !change.onlyFar;
    };
    SECTION("a material no send brought over")
    {
        living.wallMaterial = "marble";
        CHECK(waits());
    }
    SECTION("a see-through material")
    {
        living.wallMaterial = "glass";
        CHECK(waits());
    }
    SECTION("another texture placement")
    {
        base.paint.looks["brick"].placement = "turned";
        living.wallMaterial = "brick";
        CHECK(waits());
    }
    SECTION("a picture that changed in the library since")
    {
        base.paint.looks["brick"].files["no such file.png"] = "1 1";
        living.wallMaterial = "brick";
        CHECK(waits());
    }
    SECTION("a wall that now names its own material")
    {
        project.plan.floors[0].walls[6].materialInside = "brick";
        CHECK(waits());
    }
    SECTION("a slot two rooms share, with only one of them painted")
    {
        project.plan.floors[0].rooms[1].type = "living";
        base = sentBase(project);
        living.wallMaterial = "brick";
        CHECK(waits());
        project.plan.floors[0].rooms[1].wallMaterial = "brick";
        CHECK(changeOf(base, project).paint.size() == 1);
    }
}

TEST_CASE("The facts of a send name the library materials the materials file lists", "[live][paint]")
{
    MaterialTestLibrary lib("live-paint");
    lib.add("white", "White");
    lib.add("brick", "Brick");
    const fs::path file = lib.tmp.path() / "materials.json";
    writeBytes(file, R"({"materials":[
        {"key":"Living_Wall","material":"white","asset":null,"blend":"opaque"},
        {"key":"Bedroom_Wall","material":"brick","asset":null,"blend":"opaque"},
        {"key":"Chair_Seat","material":"brick","asset":"chair","blend":"opaque"},
        {"key":"Stair","material":null,"asset":null,"blend":"opaque"}]})");
    const LivePaintFacts facts = livePaintFacts(twoRooms(), file, lib.paths);
    CHECK(facts.shown.size() == 2);
    REQUIRE(facts.looks.count("white") == 1);
    REQUIRE(facts.looks.count("brick") == 1);
    CHECK(facts.looks.at("white").tile == TileSize{1.0, 0.5});
    CHECK(facts.looks.at("white").files.size() == 4);
    CHECK_FALSE(facts.slotList.empty());
    CHECK(livePaintFacts(twoRooms(), file, std::nullopt).shown.empty());
}

TEST_CASE("A kept send reads back with the materials of the send before it", "[live][paint]")
{
    TempDir tmp("live-paint-kept");
    const Project project = twoRooms();
    const fs::path assembly = tmp.path() / "assembly.json";
    writeBytes(assembly, "{}");
    EngineLinkReport report;
    report.contentPath = "/Game/Plynth/House";
    report.exported.assemblyFile = assembly;
    const fs::path paint = tmp.path() / "build" / "links" / "unreal" / std::string(kLiveFolder) / "paint.json";

    LivePaintFacts facts = sentBase(project).paint;
    report.jobId = "link-1";
    keepLiveBase(tmp.path(), "unreal", project, report, true, facts);
    REQUIRE(fs::exists(paint));
    facts.looks.erase("brick");
    report.jobId = "link-2";
    keepLiveBase(tmp.path(), "unreal", project, report, true, facts);
    auto json = nlohmann::json::parse(readTextFile(paint));
    CHECK(json["job_id"] == "link-2");
    CHECK(json["looks"].contains("brick"));

    Project other = project;
    other.settings.budget.textureSize = 1024;
    keepLiveBase(tmp.path(), "unreal", other, report, true, facts);
    json = nlohmann::json::parse(readTextFile(paint));
    CHECK_FALSE(json["looks"].contains("brick"));
}

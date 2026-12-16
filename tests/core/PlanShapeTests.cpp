#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/Plan.h>
#include <plynth/core/PartAssets.h>
#include <plynth/core/PlanShapes.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/commands/DeleteCommands.h>
#include <plynth/core/commands/FloorCommands.h>
#include <plynth/core/commands/PartAssetCommands.h>
#include <plynth/core/commands/ShapeCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// The square project with its inside as room r1, an opening o1 on wall w1 and the floor f1.
Project squareHouse()
{
    Project p = test::squareProjectWithWalls();
    Room room;
    room.id = "r1";
    room.walls = {"w1", "w2", "w3", "w4"};
    p.plan.floors[0].rooms.push_back(room);
    Opening o = test::doorOn("w1", 2.0);
    o.id = "o1";
    p.plan.floors[0].openings.push_back(o);
    return p;
}

// A wall decal on w2, left side.
Decal wallDecal()
{
    Decal d;
    d.decal = "damp_stain";
    d.surface = DecalSurface::Wall;
    d.wall = "w2";
    d.side = WallSide::Left;
    d.x = 4.0;
    d.y = 2.0;
    d.z = 0.5;
    return d;
}

// A floor decal.
Decal floorDecal()
{
    Decal d;
    d.decal = "crack_1";
    d.surface = DecalSurface::Floor;
    d.x = 2.0;
    d.y = 2.0;
    d.z = 0.0;
    return d;
}

// A dome with a door, round the middle of the square.
Shell dome()
{
    Shell s;
    s.type = "dome";
    s.outline = {{1.0, 1.0}, {3.0, 1.0}, {3.0, 3.0}, {1.0, 3.0}};
    s.rise = 2.5;
    s.thickness = 0.25;
    ShellOpening o;
    o.angle = 90.0;
    s.openings.push_back(o);
    return s;
}

// The plan file text as Plynth saves it.
std::string savedText(const nlohmann::ordered_json& json)
{
    return json.dump(2, ' ', false, nlohmann::ordered_json::error_handler_t::replace) + "\n";
}

// Reads a format fixture as text.
std::string fixture(const char* name)
{
    return test::readTextFile(std::filesystem::path(PLYNTH_FORMATS_DIR) / name);
}

// Replaces the first "version": N in a plan text.
std::string withVersion(std::string text, int from, int to)
{
    const std::string old = "\"version\": " + std::to_string(from) + ",";
    const std::size_t at = text.find(old);
    REQUIRE(at != std::string::npos);
    text.replace(at, old.size(), "\"version\": " + std::to_string(to) + ",");
    return text;
}

}

TEST_CASE("a plan that uses no shape field writes none of the plan 15 keys", "[core][plan][json][shapes15]")
{
    Project p = squareHouse();
    const nlohmann::ordered_json json = planToJson(p.plan);
    CHECK(json["version"] == 19);
    const std::string text = json.dump();
    for (const char* key : {"level_offset", "steps_at_doors", "\"jali\"", "\"lean\"", "\"batter\"", "\"shells\"", "\"decals\""}) {
        INFO(key);
        CHECK(text.find(key) == std::string::npos);
    }
}

TEST_CASE("the shape fields are written when used and read back", "[core][plan][json][shapes15]")
{
    Project p = squareHouse();
    Floor& floor = p.plan.floors[0];
    floor.walls[0].lean = -7.5;
    floor.walls[0].batter = 0.05;
    floor.rooms[0].levelOffset = -0.6;
    floor.stepsAtDoors = false;
    floor.openings[0].fill = "jali";
    JaliFill jali;
    jali.pattern = "image";
    jali.image = "patterns/screen.png";
    jali.thickness = 0.06;
    jali.depth = 0.04;
    floor.openings[0].jali = jali;
    Decal d = wallDecal();
    d.id = "dc1";
    floor.decals.push_back(d);
    Shell s = dome();
    s.id = "sh1";
    s.openings[0].id = "so1";
    floor.shells.push_back(s);

    const nlohmann::ordered_json json = planToJson(p.plan);
    const auto& jf = json["floors"][0];
    CHECK(jf["walls"][0]["lean"] == -7.5);
    CHECK(jf["walls"][0]["batter"] == 0.05);
    CHECK(jf["rooms"][0]["level_offset"] == -0.6);
    CHECK(jf["steps_at_doors"] == false);
    CHECK(jf["openings"][0]["jali"]["pattern"] == "image");
    CHECK(jf["openings"][0]["jali"]["image"] == "patterns/screen.png");
    CHECK(jf["decals"][0]["surface"] == "wall");
    CHECK(jf["decals"][0]["side"] == "left");
    CHECK(jf["shells"][0]["openings"][0]["angle"] == 90.0);
    CHECK_FALSE(jf["walls"][1].contains("lean"));
    CHECK(plynth::test::schemaProblem("plan.schema.json", nlohmann::json::parse(json.dump())) == "");
    CHECK(plynth::test::schemaProblem("plan.v14.schema.json", nlohmann::json::parse(json.dump())) != "");

    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK_FALSE(read.migrated);
    CHECK(read.plan == p.plan);
}

TEST_CASE("a plan 14 file opens as plan 15 with every shape field at its default and saves with only its version changed",
          "[core][plan][json][shapes15]")
{
    const std::string text = fixture("plan.v14.json");
    const PlanRead read = planFromJson(nlohmann::ordered_json::parse(text));
    test::requireOk(read.status);
    CHECK(read.migrated);
    CHECK(read.fileVersion == 14);
    for (const Floor& floor : read.plan.floors) {
        CHECK(floor.stepsAtDoors);
        CHECK(floor.decals.empty());
        CHECK(floor.shells.empty());
        for (const Wall& w : floor.walls) {
            CHECK(w.lean == 0.0);
            CHECK(w.batter == 0.0);
        }
        for (const Room& r : floor.rooms) CHECK(r.levelOffset == 0.0);
        for (const Opening& o : floor.openings) CHECK_FALSE(o.jali);
    }
    CHECK(savedText(planToJson(read.plan)) == test::withoutRoomDressing(withVersion(text, 14, 19)));
}

TEST_CASE("the plan 15 fixture keeps its shape fields and saves with only its version changed", "[core][plan][json][shapes15]")
{
    const std::string text = fixture("plan.v15.json");
    const PlanRead read = planFromJson(nlohmann::ordered_json::parse(text));
    test::requireOk(read.status);
    CHECK(read.migrated);
    CHECK(read.fileVersion == 15);
    const Floor& floor = read.plan.floors[0];
    CHECK(floor.walls[0].lean == Approx(5.0));
    CHECK(floor.walls[0].batter == Approx(0.05));
    CHECK(floor.rooms[0].levelOffset == Approx(0.45));
    CHECK_FALSE(floor.stepsAtDoors);
    const Opening* plain = findOpening(floor, "o2v396xyw");
    REQUIRE(plain != nullptr);
    REQUIRE(plain->jali);
    CHECK(plain->jali->pattern == "lattice");
    const Opening* masked = findOpening(floor, "o2n097afy");
    REQUIRE(masked != nullptr);
    REQUIRE(masked->jali);
    CHECK(masked->jali->image == std::optional<std::string>("patterns/screen.png"));
    REQUIRE(masked->jali->asset);
    CHECK(masked->jali->asset->id == "jali_panel");
    REQUIRE(floor.decals.size() == 2);
    CHECK(floor.decals[0].surface == DecalSurface::Wall);
    CHECK(floor.decals[1].surface == DecalSurface::Floor);
    REQUIRE(floor.shells.size() == 1);
    CHECK(floor.shells[0].openings.size() == 1);
    test::requirePlanValid(read.plan);
    for (const Decal& decal : floor.decals) CHECK_FALSE(decal.style.has_value());
    CHECK(savedText(planToJson(read.plan)) == test::withoutRoomDressing(withVersion(text, 15, 19)));
}

TEST_CASE("the plan 16 fixture keeps the style of a decal and saves as plan 18 without the dressing switch", "[core][plan][json][styles16]")
{
    const std::string text = fixture("plan.v16.json");
    const PlanRead read = planFromJson(nlohmann::ordered_json::parse(text));
    test::requireOk(read.status);
    CHECK(read.migrated);
    CHECK(read.fileVersion == 16);
    const Floor& floor = read.plan.floors[0];
    REQUIRE(floor.decals.size() == 2);
    CHECK(floor.decals[0].style == std::optional<std::string>("cottage"));
    CHECK_FALSE(floor.decals[1].style.has_value());
    test::requirePlanValid(read.plan);
    CHECK(savedText(planToJson(read.plan)) == withVersion(fixture("plan.v17.json"), 17, 19));
    CHECK(plynth::test::schemaProblem("plan.v16.schema.json", nlohmann::json::parse(text)) == "");
    CHECK(plynth::test::schemaProblem("plan.v15.schema.json", nlohmann::json::parse(text)) != "");
    CHECK(plynth::test::schemaProblem("plan.v17.schema.json", nlohmann::json::parse(fixture("plan.v17.json"))) == "");
    CHECK(plynth::test::schemaProblem("plan.schema.json", nlohmann::json::parse(text)) != "");
}

TEST_CASE("the plan 17 fixture opens unchanged and saves as plan 19 with only its version changed", "[core][plan][json][lightplan18]")
{
    const std::string text = fixture("plan.v17.json");
    const PlanRead read = planFromJson(nlohmann::ordered_json::parse(text));
    test::requireOk(read.status);
    CHECK(read.migrated);
    CHECK(read.fileVersion == 17);
    test::requirePlanValid(read.plan);
    for (const Floor& floor : read.plan.floors) {
        for (const LightMarker& light : floor.lights) {
            CHECK_FALSE(light.fixture.has_value());
            CHECK_FALSE(light.planned);
            CHECK(light.scenes.empty());
        }
    }
    CHECK_FALSE(read.plan.lightScene.has_value());
    CHECK(savedText(planToJson(read.plan)) == withVersion(text, 17, 19));
    CHECK(plynth::test::schemaProblem("plan.v17.schema.json", nlohmann::json::parse(text)) == "");
    CHECK(plynth::test::schemaProblem("plan.schema.json", nlohmann::json::parse(text)) != "");
}

TEST_CASE("the plan 18 fixture keeps the light plan fields and the details and saves with only its version changed", "[core][plan][json][lightplan18]")
{
    const std::string text = fixture("plan.v18.json");
    const PlanRead read = planFromJson(nlohmann::ordered_json::parse(text));
    test::requireOk(read.status);
    CHECK(read.migrated);
    CHECK(read.fileVersion == 18);
    const LightMarker* light = findLight(read.plan.floors[0], "l5z2aqmt0");
    REQUIRE(light != nullptr);
    CHECK(light->fixture == std::optional<std::string>("downlight"));
    CHECK(light->role == std::optional<LightRole>(LightRole::Main));
    CHECK(light->rotation == Approx(90.0));
    CHECK(light->lumens == std::optional<double>(800.0));
    CHECK(light->kelvin == std::optional<double>(2700.0));
    CHECK(light->ies == std::optional<std::string>("downlight_wide"));
    CHECK(light->iesBrightness);
    REQUIRE(light->scenes.size() == 3);
    CHECK(light->scenes[1].scene == "evening");
    CHECK(light->scenes[1].level == Approx(0.6));
    CHECK(light->planned);
    CHECK(read.plan.lightScene == std::optional<std::string>("evening"));
    REQUIRE(read.plan.details.skirtingAsset.has_value());
    CHECK(read.plan.details.skirtingAsset->id == "oak_skirting");
    CHECK(read.plan.details.roomTypes.size() == 1);
    CHECK(savedText(planToJson(read.plan)) == withVersion(text, 18, 19));
    CHECK(plynth::test::schemaProblem("plan.v18.schema.json", nlohmann::json::parse(text)) == "");
    CHECK(plynth::test::schemaProblem("plan.schema.json", nlohmann::json::parse(text)) != "");
    CHECK(plynth::test::schemaProblem("plan.v17.schema.json", nlohmann::json::parse(text)) != "");
}

TEST_CASE("a decal writes its style only when it has one and refuses a bad style name", "[core][plan][json][styles16]")
{
    Project p = squareHouse();
    Floor& floor = p.plan.floors[0];
    Decal d;
    d.id = "dc1";
    d.decal = "decal_ground_dirt";
    d.surface = DecalSurface::Floor;
    d.x = 1.0;
    d.y = 1.0;
    d.z = 0.0;
    floor.decals.push_back(d);
    nlohmann::ordered_json json = planToJson(p.plan);
    CHECK_FALSE(json["floors"][0]["decals"][0].contains("style"));

    floor.decals[0].style = "cottage";
    json = planToJson(p.plan);
    CHECK(json["floors"][0]["decals"][0]["style"] == "cottage");
    CHECK(plynth::test::schemaProblem("plan.schema.json", nlohmann::json::parse(json.dump())) == "");
    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(read.plan == p.plan);

    floor.decals[0].style = "not valid";
    CHECK(checkPlan(p.plan).code == ErrorCode::InvalidValue);
}

TEST_CASE("every shape value out of range is refused by checkPlan with a clear message", "[core][plan][shapes15]")
{
    struct Case {
        const char* name;
        void (*change)(Plan&);
        const char* where;
        const char* words;
    };
    const std::vector<Case> cases = {
        {"lean", [](Plan& p) { p.floors[0].walls[0].lean = 46.0; }, "/floors/0/walls/0/lean", "-45 to 45"},
        {"batter", [](Plan& p) { p.floors[0].walls[0].batter = 2.5; }, "/floors/0/walls/0/batter", "-2 to 2"},
        {"level", [](Plan& p) { p.floors[0].rooms[0].levelOffset = 3.5; }, "/floors/0/rooms/0/level_offset", "-3 to 3"},
        {"jali pattern", [](Plan& p) { p.floors[0].openings[0].jali = JaliFill{"bad pattern"}; },
         "/floors/0/openings/0/jali/pattern", "not a valid name"},
        {"jali image missing",
         [](Plan& p) {
             JaliFill j;
             j.pattern = "image";
             p.floors[0].openings[0].jali = j;
         },
         "/floors/0/openings/0/jali/image", "needs an image path"},
        {"jali image on a pattern",
         [](Plan& p) {
             JaliFill j;
             j.image = "a.png";
             p.floors[0].openings[0].jali = j;
         },
         "/floors/0/openings/0/jali/image", "only be set with the pattern"},
        {"jali image outside",
         [](Plan& p) {
             JaliFill j;
             j.pattern = "image";
             j.image = "../a.png";
             p.floors[0].openings[0].jali = j;
         },
         "/floors/0/openings/0/jali/image", "inside the project folder"},
        {"jali depth",
         [](Plan& p) {
             JaliFill j;
             j.thickness = 0.05;
             j.depth = 0.1;
             p.floors[0].openings[0].jali = j;
         },
         "/floors/0/openings/0/jali/depth", "up to its thickness"},
        {"decal wall missing",
         [](Plan& p) {
             Decal d = wallDecal();
             d.id = "dc1";
             d.wall.reset();
             p.floors[0].decals.push_back(d);
         },
         "/floors/0/decals/0/wall", "needs its wall"},
        {"decal floor with a wall",
         [](Plan& p) {
             Decal d = floorDecal();
             d.id = "dc1";
             d.wall = "w1";
             p.floors[0].decals.push_back(d);
         },
         "/floors/0/decals/0/wall", "Only a wall decal"},
        {"decal size",
         [](Plan& p) {
             Decal d = wallDecal();
             d.id = "dc1";
             d.width = 0.0;
             p.floors[0].decals.push_back(d);
         },
         "/floors/0/decals/0/width", "0.01 to 20"},
        {"decal rotation",
         [](Plan& p) {
             Decal d = wallDecal();
             d.id = "dc1";
             d.rotation = 360.0;
             p.floors[0].decals.push_back(d);
         },
         "/floors/0/decals/0/rotation", "up to 360"},
        {"shell outline",
         [](Plan& p) {
             Shell s = dome();
             s.id = "sh1";
             s.outline.resize(2);
             p.floors[0].shells.push_back(s);
         },
         "/floors/0/shells/0/outline", "at least three points"},
        {"shell rise",
         [](Plan& p) {
             Shell s = dome();
             s.id = "sh1";
             s.openings[0].id = "so1";
             s.rise = 60.0;
             p.floors[0].shells.push_back(s);
         },
         "/floors/0/shells/0/rise", "0.1 to 50"},
        {"shell opening angle",
         [](Plan& p) {
             Shell s = dome();
             s.id = "sh1";
             s.openings[0].id = "so1";
             s.openings[0].angle = 400.0;
             p.floors[0].shells.push_back(s);
         },
         "/floors/0/shells/0/openings/0/angle", "up to 360"},
        {"shell opening id used twice",
         [](Plan& p) {
             Shell s = dome();
             s.id = "sh1";
             s.openings[0].id = "w1";
             p.floors[0].shells.push_back(s);
         },
         "/floors/0/shells/0/openings/0/id", "used more than once"},
    };
    test::requirePlanValid(squareHouse().plan);
    for (const Case& c : cases) {
        INFO(c.name);
        Project p = squareHouse();
        c.change(p.plan);
        const Status s = checkPlan(p.plan);
        CHECK_FALSE(s.ok());
        CHECK(s.where == c.where);
        CHECK(s.message.find(c.words) != std::string::npos);
    }
}

TEST_CASE("a plan with a newer version than 19 is refused", "[core][plan][json][shapes15]")
{
    nlohmann::ordered_json json = planToJson(squareHouse().plan);
    json["version"] = 20;
    CHECK(planFromJson(json).status.code == ErrorCode::UnsupportedVersion);
}

TEST_CASE("set room level puts the offset on the room and undo and redo keep it", "[core][shapes15][commands]")
{
    Project p = squareHouse();
    SetRoomLevelCommand c("r1", 0.45);
    test::requireOk(c.apply(p));
    CHECK(p.plan.floors[0].rooms[0].levelOffset == Approx(0.45));
    CHECK(c.floorId() == "f1");
    c.undo(p);
    CHECK(p.plan.floors[0].rooms[0].levelOffset == 0.0);
    test::requireOk(c.apply(p));
    CHECK(p.plan.floors[0].rooms[0].levelOffset == Approx(0.45));
    test::requirePlanValid(p.plan);

    SetRoomLevelCommand clear("r1", 0.0);
    test::requireOk(clear.apply(p));
    CHECK(p.plan.floors[0].rooms[0].levelOffset == 0.0);
    CHECK_FALSE(planToJson(p.plan).dump().find("level_offset") != std::string::npos);
}

TEST_CASE("set room level refuses an unknown room and an offset out of range and leaves the plan alone", "[core][shapes15][commands]")
{
    Project p = squareHouse();
    const Plan before = p.plan;
    CHECK(SetRoomLevelCommand("r9", 0.3).apply(p).code == ErrorCode::NotFound);
    CHECK(SetRoomLevelCommand("r1", 4.0).apply(p).code == ErrorCode::InvalidValue);
    CHECK(SetRoomLevelCommand("r1", std::numeric_limits<double>::infinity()).apply(p).code == ErrorCode::InvalidValue);
    CHECK(p.plan == before);
}

TEST_CASE("set steps at doors changes the floor flag and undoes", "[core][shapes15][commands]")
{
    Project p = squareHouse();
    SetFloorStepsAtDoorsCommand c("f1", false);
    test::requireOk(c.apply(p));
    CHECK_FALSE(p.plan.floors[0].stepsAtDoors);
    CHECK(planToJson(p.plan)["floors"][0]["steps_at_doors"] == false);
    c.undo(p);
    CHECK(p.plan.floors[0].stepsAtDoors);
    CHECK(SetFloorStepsAtDoorsCommand("f9", false).apply(p).code == ErrorCode::NotFound);
}

TEST_CASE("set wall lean checks the range and the top thickness", "[core][shapes15][commands]")
{
    Project p = squareHouse();
    p.plan.floors[0].walls[0].thickness = 0.3;
    SetWallLeanCommand c("w1", 10.0, 0.05);
    test::requireOk(c.apply(p));
    CHECK(p.plan.floors[0].walls[0].lean == Approx(10.0));
    CHECK(p.plan.floors[0].walls[0].batter == Approx(0.05));
    c.undo(p);
    CHECK(p.plan.floors[0].walls[0].lean == 0.0);
    CHECK(p.plan.floors[0].walls[0].batter == 0.0);

    CHECK(SetWallLeanCommand("w9", 1.0, 0.0).apply(p).code == ErrorCode::NotFound);
    CHECK(SetWallLeanCommand("w1", 50.0, 0.0).apply(p).code == ErrorCode::InvalidValue);
    const Status thin = SetWallLeanCommand("w1", 0.0, 0.14).apply(p);
    CHECK(thin.code == ErrorCode::InvalidValue);
    CHECK(thin.message.find("thinner than 0.05") != std::string::npos);
    CHECK(SetWallLeanCommand("w1", 0.0, -0.4).apply(p).ok());
    CHECK(p.plan.floors[0].walls[0].batter == Approx(-0.4));
}

TEST_CASE("set opening jali sets the pattern and the fill and clearing puts the fill back", "[core][shapes15][commands]")
{
    Project p = squareHouse();
    JaliFill jali;
    jali.pattern = "star";
    SetOpeningJaliCommand c("o1", jali);
    test::requireOk(c.apply(p));
    const Opening& o = p.plan.floors[0].openings[0];
    REQUIRE(o.jali);
    CHECK(o.jali->pattern == "star");
    CHECK(o.fill == std::optional<std::string>("jali"));
    test::requirePlanValid(p.plan);
    c.undo(p);
    CHECK_FALSE(p.plan.floors[0].openings[0].jali);
    CHECK_FALSE(p.plan.floors[0].openings[0].fill);

    test::requireOk(c.apply(p));
    SetOpeningJaliCommand clear("o1", std::nullopt);
    test::requireOk(clear.apply(p));
    CHECK_FALSE(p.plan.floors[0].openings[0].jali);
    CHECK_FALSE(p.plan.floors[0].openings[0].fill);
    clear.undo(p);
    CHECK(p.plan.floors[0].openings[0].jali);
    CHECK(p.plan.floors[0].openings[0].fill == std::optional<std::string>("jali"));
}

TEST_CASE("clearing a jali keeps a fill that is not jali", "[core][shapes15][commands]")
{
    Project p = squareHouse();
    p.plan.floors[0].openings[0].fill = "sliding_door";
    p.plan.floors[0].openings[0].jali = JaliFill{};
    SetOpeningJaliCommand clear("o1", std::nullopt);
    test::requireOk(clear.apply(p));
    CHECK(p.plan.floors[0].openings[0].fill == std::optional<std::string>("sliding_door"));
    clear.undo(p);
    CHECK(p.plan.floors[0].openings[0].jali);
}

TEST_CASE("set opening jali refuses bad values and an unknown opening", "[core][shapes15][commands]")
{
    Project p = squareHouse();
    const Plan before = p.plan;
    JaliFill bad;
    bad.pattern = "image";
    CHECK(SetOpeningJaliCommand("o1", bad).apply(p).code == ErrorCode::InvalidValue);
    CHECK(SetOpeningJaliCommand("o9", JaliFill{}).apply(p).code == ErrorCode::NotFound);
    CHECK(p.plan == before);
}

TEST_CASE("add decal gives it an id, redo keeps the id and undo removes it", "[core][shapes15][commands]")
{
    Project p = squareHouse();
    AddDecalCommand c("f1", wallDecal());
    CHECK(c.newDecalId().empty());
    test::requireOk(c.apply(p));
    const Id id = c.newDecalId();
    CHECK(id.rfind(kDecalIdPrefix, 0) == 0);
    REQUIRE(p.plan.floors[0].decals.size() == 1);
    CHECK(findFloorContaining(p.plan, id) == &p.plan.floors[0]);
    test::requirePlanValid(p.plan);
    c.undo(p);
    CHECK(p.plan.floors[0].decals.empty());
    test::requireOk(c.apply(p));
    CHECK(p.plan.floors[0].decals[0].id == id);
}

TEST_CASE("add decal refuses a wall that is not on the floor and a wall decal without a side", "[core][shapes15][commands]")
{
    Project p = squareHouse();
    Decal d = wallDecal();
    d.wall = "w9";
    CHECK(AddDecalCommand("f1", d).apply(p).code == ErrorCode::NotFound);
    d = wallDecal();
    d.side.reset();
    CHECK(AddDecalCommand("f1", d).apply(p).code == ErrorCode::InvalidValue);
    CHECK(AddDecalCommand("f9", wallDecal()).apply(p).code == ErrorCode::NotFound);
    CHECK(p.plan.floors[0].decals.empty());
}

TEST_CASE("set decal replaces the values and keeps the id", "[core][shapes15][commands]")
{
    Project p = squareHouse();
    AddDecalCommand add("f1", wallDecal());
    test::requireOk(add.apply(p));
    Decal moved = floorDecal();
    moved.width = 1.5;
    SetDecalCommand set(add.newDecalId(), moved);
    test::requireOk(set.apply(p));
    const Decal& d = p.plan.floors[0].decals[0];
    CHECK(d.id == add.newDecalId());
    CHECK(d.surface == DecalSurface::Floor);
    CHECK(d.width == Approx(1.5));
    CHECK_FALSE(d.wall);
    set.undo(p);
    CHECK(p.plan.floors[0].decals[0].surface == DecalSurface::Wall);
    CHECK(SetDecalCommand("dc9", moved).apply(p).code == ErrorCode::NotFound);
}

TEST_CASE("editing a decal a style laid makes it the user's and undo gives the style back", "[core][shapes15][commands][styles16]")
{
    Project p = squareHouse();
    Decal laid = floorDecal();
    laid.style = "cottage";
    AddDecalCommand add("f1", laid);
    test::requireOk(add.apply(p));
    REQUIRE(p.plan.floors[0].decals[0].style.has_value());
    Decal edited = p.plan.floors[0].decals[0];
    edited.width = 1.25;
    SetDecalCommand set(add.newDecalId(), edited);
    test::requireOk(set.apply(p));
    CHECK(p.plan.floors[0].decals[0].width == Approx(1.25));
    CHECK_FALSE(p.plan.floors[0].decals[0].style.has_value());
    set.undo(p);
    CHECK(p.plan.floors[0].decals[0].style == std::optional<std::string>("cottage"));
}

TEST_CASE("remove decal puts the decal back at the same place on undo", "[core][shapes15][commands]")
{
    Project p = squareHouse();
    AddDecalCommand a("f1", wallDecal());
    AddDecalCommand b("f1", floorDecal());
    test::requireOk(a.apply(p));
    test::requireOk(b.apply(p));
    RemoveDecalCommand remove(a.newDecalId());
    test::requireOk(remove.apply(p));
    REQUIRE(p.plan.floors[0].decals.size() == 1);
    remove.undo(p);
    REQUIRE(p.plan.floors[0].decals.size() == 2);
    CHECK(p.plan.floors[0].decals[0].id == a.newDecalId());
    CHECK(RemoveDecalCommand("dc9").apply(p).code == ErrorCode::NotFound);
}

TEST_CASE("add shell gives the shell and its openings ids and redo keeps them", "[core][shapes15][commands]")
{
    Project p = squareHouse();
    Shell s = dome();
    s.openings.push_back(ShellOpening{});
    s.openings[1].type = OpeningType::Window;
    s.openings[1].angle = 200.0;
    AddShellCommand c("f1", s);
    test::requireOk(c.apply(p));
    const Shell& added = p.plan.floors[0].shells[0];
    CHECK(added.id == c.newShellId());
    CHECK(added.id.rfind(kShellIdPrefix, 0) == 0);
    REQUIRE(added.openings.size() == 2);
    CHECK(added.openings[0].id.rfind(kShellOpeningIdPrefix, 0) == 0);
    CHECK(added.openings[0].id != added.openings[1].id);
    test::requirePlanValid(p.plan);
    const Id first = added.openings[0].id;
    const Id second = added.openings[1].id;
    c.undo(p);
    CHECK(p.plan.floors[0].shells.empty());
    test::requireOk(c.apply(p));
    CHECK(p.plan.floors[0].shells[0].openings[0].id == first);
    CHECK(p.plan.floors[0].shells[0].openings[1].id == second);
}

TEST_CASE("add shell refuses a bad outline, a missing floor and a taken opening id", "[core][shapes15][commands]")
{
    Project p = squareHouse();
    Shell bad = dome();
    bad.outline.resize(2);
    CHECK(AddShellCommand("f1", bad).apply(p).code == ErrorCode::InvalidValue);
    CHECK(AddShellCommand("f9", dome()).apply(p).code == ErrorCode::NotFound);
    Shell taken = dome();
    taken.openings[0].id = "o1";
    CHECK(AddShellCommand("f1", taken).apply(p).code == ErrorCode::AlreadyExists);
    CHECK(p.plan.floors[0].shells.empty());
}

TEST_CASE("set shell replaces the values, keeps the id and gives new openings ids", "[core][shapes15][commands]")
{
    Project p = squareHouse();
    AddShellCommand add("f1", dome());
    test::requireOk(add.apply(p));
    const Id ownOpening = p.plan.floors[0].shells[0].openings[0].id;

    Shell changed = p.plan.floors[0].shells[0];
    changed.rise = 4.0;
    changed.type = "vault";
    ShellOpening more;
    more.type = OpeningType::Window;
    more.angle = 270.0;
    changed.openings.push_back(more);
    SetShellCommand set(add.newShellId(), changed);
    test::requireOk(set.apply(p));
    const Shell& now = p.plan.floors[0].shells[0];
    CHECK(now.id == add.newShellId());
    CHECK(now.type == "vault");
    REQUIRE(now.openings.size() == 2);
    CHECK(now.openings[0].id == ownOpening);
    CHECK_FALSE(now.openings[1].id.empty());
    test::requirePlanValid(p.plan);
    const Id minted = now.openings[1].id;
    set.undo(p);
    CHECK(p.plan.floors[0].shells[0].openings.size() == 1);
    CHECK(p.plan.floors[0].shells[0].type == "dome");
    test::requireOk(set.apply(p));
    CHECK(p.plan.floors[0].shells[0].openings[1].id == minted);
    CHECK(SetShellCommand("sh9", changed).apply(p).code == ErrorCode::NotFound);
}

TEST_CASE("remove shell takes its openings with it and undo puts them back", "[core][shapes15][commands]")
{
    Project p = squareHouse();
    AddShellCommand add("f1", dome());
    test::requireOk(add.apply(p));
    const Shell before = p.plan.floors[0].shells[0];
    RemoveShellCommand remove(add.newShellId());
    test::requireOk(remove.apply(p));
    CHECK(p.plan.floors[0].shells.empty());
    CHECK((remove.changes() & Change::Roofs) != 0);
    remove.undo(p);
    CHECK(p.plan.floors[0].shells[0] == before);
}

TEST_CASE("deleting a wall removes the decals on it and deleting by id removes decals and shells", "[core][shapes15][commands]")
{
    Project p = squareHouse();
    AddDecalCommand onWall("f1", wallDecal());
    AddDecalCommand onFloor("f1", floorDecal());
    AddShellCommand shell("f1", dome());
    test::requireOk(onWall.apply(p));
    test::requireOk(onFloor.apply(p));
    test::requireOk(shell.apply(p));

    const std::vector<Id> wallIds = {"w2"};
    DeleteBuild byWall = makeDeleteCommand(p.plan, wallIds);
    test::requireOk(byWall.status);
    CHECK(std::find(byWall.removes.decals.begin(), byWall.removes.decals.end(), onWall.newDecalId()) != byWall.removes.decals.end());
    CHECK(std::find(byWall.removes.decals.begin(), byWall.removes.decals.end(), onFloor.newDecalId()) == byWall.removes.decals.end());

    const std::vector<Id> named = {onFloor.newDecalId(), shell.newShellId()};
    DeleteBuild byId = makeDeleteCommand(p.plan, named);
    test::requireOk(byId.status);
    REQUIRE(byId.command);
    test::requireOk(byId.command->apply(p));
    CHECK(p.plan.floors[0].shells.empty());
    REQUIRE(p.plan.floors[0].decals.size() == 1);
    CHECK(p.plan.floors[0].decals[0].id == onWall.newDecalId());
    byId.command->undo(p);
    CHECK(p.plan.floors[0].decals.size() == 2);
    CHECK(p.plan.floors[0].shells.size() == 1);
}

TEST_CASE("copying a floor copies decals, shells, level offsets and the steps flag with new ids", "[core][shapes15][commands]")
{
    Project p = squareHouse();
    p.plan.floors[0].rooms[0].levelOffset = 0.3;
    p.plan.floors[0].walls[0].lean = 3.0;
    p.plan.floors[0].stepsAtDoors = false;
    AddDecalCommand decal("f1", wallDecal());
    AddShellCommand shell("f1", dome());
    test::requireOk(decal.apply(p));
    test::requireOk(shell.apply(p));

    CopyFloorCommand copy("f1", 1, {}, false);
    test::requireOk(copy.apply(p));
    REQUIRE(copy.targetFloorIds().size() == 1);
    const Floor* target = findFloor(p.plan, copy.targetFloorIds()[0]);
    REQUIRE(target != nullptr);
    REQUIRE(target->decals.size() == 1);
    REQUIRE(target->shells.size() == 1);
    CHECK(target->decals[0].id != decal.newDecalId());
    CHECK(target->decals[0].wall != std::optional<Id>("w2"));
    CHECK(findWall(*target, *target->decals[0].wall) != nullptr);
    CHECK(target->shells[0].id != shell.newShellId());
    CHECK(target->shells[0].openings[0].id != p.plan.floors[0].shells[0].openings[0].id);
    CHECK(target->rooms[0].levelOffset == Approx(0.3));
    CHECK(target->walls[0].lean == Approx(3.0));
    CHECK_FALSE(target->stepsAtDoors);
    test::requirePlanValid(p.plan);
}

TEST_CASE("the decal and jali part asset hosts take an asset and fall back when it is taken off", "[core][shapes15][partasset]")
{
    Project p = squareHouse();
    AddDecalCommand decal("f1", wallDecal());
    test::requireOk(decal.apply(p));
    JaliFill jali;
    test::requireOk(SetOpeningJaliCommand("o1", jali).apply(p));

    std::vector<std::string> hosts;
    for (const PartAssetHost* host : allPartAssetHosts()) hosts.emplace_back(host->id());
    CHECK(std::find(hosts.begin(), hosts.end(), "decal") != hosts.end());
    CHECK(std::find(hosts.begin(), hosts.end(), "jali") != hosts.end());

    PartAsset asset;
    asset.id = "stain_mesh";
    asset.size = {0.6, 0.01, 0.9};
    SetPartAssetCommand swapDecal(decal.newDecalId(), "decal", asset);
    test::requireOk(swapDecal.apply(p));
    REQUIRE(p.plan.floors[0].decals[0].asset);
    CHECK(p.plan.floors[0].decals[0].asset->id == "stain_mesh");
    test::requirePlanValid(p.plan);
    swapDecal.undo(p);
    CHECK_FALSE(p.plan.floors[0].decals[0].asset);

    asset.id = "jali_panel";
    SetPartAssetCommand swapJali("o1", "jali", asset);
    test::requireOk(swapJali.apply(p));
    REQUIRE(p.plan.floors[0].openings[0].jali->asset);
    CHECK(p.plan.floors[0].openings[0].jali->asset->id == "jali_panel");
    test::requirePlanValid(p.plan);
    SetPartAssetCommand takeOff("o1", "jali", std::nullopt);
    test::requireOk(takeOff.apply(p));
    CHECK_FALSE(p.plan.floors[0].openings[0].jali->asset);

    Project plain = squareHouse();
    CHECK(SetPartAssetCommand("o1", "jali", asset).apply(plain).code == ErrorCode::NotFound);
}

TEST_CASE("new ids of decals and shells never match an id in use", "[core][shapes15]")
{
    Project p = squareHouse();
    AddDecalCommand decal("f1", wallDecal());
    AddShellCommand shell("f1", dome());
    test::requireOk(decal.apply(p));
    test::requireOk(shell.apply(p));
    CHECK(idInUse(p.plan, decal.newDecalId()));
    CHECK(idInUse(p.plan, shell.newShellId()));
    CHECK(idInUse(p.plan, p.plan.floors[0].shells[0].openings[0].id));
    CHECK(isValidId(decal.newDecalId()));
}

TEST_CASE("decal surface names round trip", "[core][shapes15]")
{
    for (const DecalSurface s : {DecalSurface::Wall, DecalSurface::Floor, DecalSurface::Ceiling}) {
        CHECK(decalSurfaceFromName(decalSurfaceName(s)) == std::optional<DecalSurface>(s));
    }
    CHECK_FALSE(decalSurfaceFromName("roof"));
}

TEST_CASE("a room's own ceiling height is written only when set, checked against the floor and set by a command", "[core][shapes15][commands]")
{
    Project p = squareHouse();
    CHECK_FALSE(planToJson(p.plan)["floors"][0]["rooms"][0].contains("ceiling_height"));
    const double floorHeight = p.plan.floors[0].ceilingHeight;

    SetRoomCeilingCommand c("r1", 4.5);
    test::requireOk(c.apply(p));
    CHECK(p.plan.floors[0].rooms[0].ceilingHeight == std::optional<double>(4.5));
    test::requirePlanValid(p.plan);
    const nlohmann::ordered_json json = planToJson(p.plan);
    CHECK(json["floors"][0]["rooms"][0]["ceiling_height"] == 4.5);
    CHECK(plynth::test::schemaProblem("plan.schema.json", nlohmann::json::parse(json.dump())) == "");
    CHECK(planFromJson(json).plan == p.plan);
    c.undo(p);
    CHECK_FALSE(p.plan.floors[0].rooms[0].ceilingHeight);

    const Plan before = p.plan;
    CHECK(SetRoomCeilingCommand("r1", floorHeight * 3.5).apply(p).code == ErrorCode::InvalidValue);
    CHECK(SetRoomCeilingCommand("r1", floorHeight * 0.4).apply(p).code == ErrorCode::InvalidValue);
    CHECK(SetRoomCeilingCommand("r9", 3.0).apply(p).code == ErrorCode::NotFound);
    CHECK(p.plan == before);

    p.plan.floors[0].rooms[0].ceilingHeight = floorHeight * 4.0;
    const Status s = checkPlan(p.plan);
    CHECK(s.where == "/floors/0/rooms/0/ceiling_height");
    CHECK(s.message.find("half to three times") != std::string::npos);

    p.plan.floors[0].rooms[0].ceilingHeight = 4.0;
    test::requireOk(SetRoomCeilingCommand("r1", std::nullopt).apply(p));
    CHECK_FALSE(p.plan.floors[0].rooms[0].ceilingHeight);
}

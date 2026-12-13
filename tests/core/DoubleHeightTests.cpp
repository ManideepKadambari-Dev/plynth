#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildFinish.h>
#include <plynth/core/BuildGeometry.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/DoubleHeight.h>
#include <plynth/core/FloorVoids.h>
#include <plynth/core/Items.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/SplitLevels.h>
#include <plynth/core/Storeys.h>
#include <plynth/core/commands/ShapeCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// A floor holding a 6 m wide square from y0 down to y 6, 3 m high, with 0.2 m walls and one room, its ids starting with
// the floor's.
Floor squareFloor(int n, double y0)
{
    const std::string f = "f" + std::to_string(n);
    Floor floor;
    floor.id = f;
    floor.name = "Floor " + std::to_string(n);
    floor.ceilingHeight = 3.0;
    floor.slabThickness = 0.2;
    floor.points = {{f + "p1", 0.0, y0, 0.0}, {f + "p2", 6.0, y0, 0.0}, {f + "p3", 6.0, 6.0, 0.0}, {f + "p4", 0.0, 6.0, 0.0}};
    Room room;
    room.id = f + "r1";
    for (int i = 0; i < 4; ++i) {
        Wall w;
        w.id = f + "w" + std::to_string(i + 1);
        w.from = f + "p" + std::to_string(i + 1);
        w.to = f + "p" + std::to_string((i + 1) % 4 + 1);
        w.thickness = 0.2;
        floor.walls.push_back(w);
        room.walls.push_back(w.id);
    }
    floor.rooms.push_back(room);
    return floor;
}

// Two floors: the room of the first is height tall from its floor. The second floor starts at y0 on the plan, so 0 stands
// right over the first and 3 covers its back half only.
Project house(double height, double upperY0 = 0.0)
{
    Project p = test::squareProjectWithWalls();
    p.plan.floors.clear();
    p.plan.floors.push_back(squareFloor(1, 0.0));
    p.plan.floors.push_back(squareFloor(2, upperY0));
    p.plan.floors[0].rooms[0].ceilingHeight = height;
    return p;
}

// Two rooms side by side on the first floor, a tall one on the left (x 0 to 3) and one at the storey on the right, divided
// by wall f1w7. The second floor is the whole 6 by 6 square with no wall between, so only the dividing wall is free.
Project gallery(double height)
{
    Project p = house(height);
    Floor f;
    f.id = "f1";
    f.name = "Floor 1";
    f.ceilingHeight = 3.0;
    f.slabThickness = 0.2;
    f.points = {{"f1p1", 0.0, 0.0, 0.0}, {"f1p2", 3.0, 0.0, 0.0}, {"f1p3", 6.0, 0.0, 0.0},
                {"f1p4", 6.0, 6.0, 0.0}, {"f1p5", 3.0, 6.0, 0.0}, {"f1p6", 0.0, 6.0, 0.0}};
    const char* ends[7][2] = {{"f1p1", "f1p2"}, {"f1p2", "f1p3"}, {"f1p3", "f1p4"}, {"f1p4", "f1p5"},
                              {"f1p5", "f1p6"}, {"f1p6", "f1p1"}, {"f1p2", "f1p5"}};
    for (int i = 0; i < 7; ++i) {
        Wall w;
        w.id = "f1w" + std::to_string(i + 1);
        w.from = ends[i][0];
        w.to = ends[i][1];
        w.thickness = 0.2;
        f.walls.push_back(w);
    }
    Room tall;
    tall.id = "f1r1";
    tall.walls = {"f1w1", "f1w7", "f1w5", "f1w6"};
    tall.ceilingHeight = height;
    Room low;
    low.id = "f1r2";
    low.walls = {"f1w2", "f1w3", "f1w4", "f1w7"};
    f.rooms = {tall, low};
    p.plan.floors[0] = f;
    return p;
}

// The area of polygons with their holes taken out.
double areaOf(const std::vector<WorldPolygon>& polygons)
{
    double area = 0.0;
    for (const WorldPolygon& p : polygons) {
        area += std::fabs(signedArea(p.outline));
        for (const std::vector<Vec2>& hole : p.holes) area -= std::fabs(signedArea(hole));
    }
    return area;
}

// The hole count of every polygon of a list, added up.
std::size_t holeCount(const std::vector<WorldPolygon>& polygons)
{
    std::size_t n = 0;
    for (const WorldPolygon& p : polygons) n += p.holes.size();
    return n;
}

// Whether a list of problems holds a code about an object.
bool has(const std::vector<BuildProblem>& problems, const std::string& code, const Id& object)
{
    return std::any_of(problems.begin(), problems.end(),
                       [&](const BuildProblem& p) { return p.code == code && p.object == object; });
}

// The rail parts of the opening of a room on a floor.
std::size_t railParts(const BuildPlan& plan, std::size_t floor, const Id& room)
{
    std::size_t n = 0;
    for (const BuildPart& part : plan.floorParts.at(floor)) {
        if (part.kind == "void_railing" && part.id == std::string(kDoubleHeightVoidPrefix) + room) ++n;
    }
    return n;
}

}

TEST_CASE("a room taller than its floor with a floor above is double height", "[core][doubleheight]")
{
    const Project p = house(6.2);
    const std::vector<DoubleHeightRoom> rooms = doubleHeightRooms(p.plan);
    REQUIRE(rooms.size() == 1);
    CHECK(rooms[0].floor == "f1");
    CHECK(rooms[0].room == "f1r1");
    CHECK(rooms[0].upperFloor == "f2");
    CHECK(rooms[0].ceiling == Approx(6.2));
    CHECK(rooms[0].storey == Approx(3.0));
    CHECK(rooms[0].opening.id == "dh_f1r1");
    CHECK(isDoubleHeightVoid(rooms[0].opening));
    CHECK(rooms[0].opening.railing);
    CHECK(rooms[0].opening.outline.size() == 4);
}

TEST_CASE("a plan with no tall room has no double height rooms and is not copied", "[core][doubleheight]")
{
    Project p = house(2.5);
    CHECK(doubleHeightRooms(p.plan).empty());
    CHECK_FALSE(withDoubleHeight(p.plan));
    CHECK(doubleHeightProblems(p.plan).empty());
    p.plan.floors[0].rooms[0].ceilingHeight.reset();
    CHECK_FALSE(withDoubleHeight(p.plan));
}

TEST_CASE("a ceiling in the slab or past the floor above is held", "[core][doubleheight]")
{
    Project inSlab = house(3.1);
    CHECK(doubleHeightRooms(inSlab.plan).empty());
    CHECK(has(levelProblems(inSlab.plan), "room_ceiling_in_slab", "f1r1"));
    const std::optional<Plan> held = limitedLevels(inSlab.plan);
    REQUIRE(held);
    CHECK(roomLevel(held->floors[0], held->floors[0].rooms[0]).ceiling == Approx(3.0));

    Project tooTall = house(8.0);
    const std::vector<DoubleHeightRoom> rooms = doubleHeightRooms(tooTall.plan);
    REQUIRE(rooms.size() == 1);
    CHECK(rooms[0].ceiling == Approx(6.2));
    CHECK(has(levelProblems(tooTall.plan), "room_ceiling_too_tall", "f1r1"));

    Project top = house(5.0);
    top.plan.floors.pop_back();
    CHECK(doubleHeightRooms(top.plan).empty());
    CHECK(has(levelProblems(top.plan), "room_ceiling_too_tall", "f1r1"));
}

TEST_CASE("a taller ceiling at the top of the reach is left alone and a lower one in the storey is too", "[core][doubleheight]")
{
    Project p = house(6.2);
    CHECK_FALSE(limitedLevels(p.plan));
    CHECK(levelProblems(p.plan).empty());
    p.plan.floors[0].rooms[0].ceilingHeight = 3.0;
    CHECK(doubleHeightRooms(p.plan).empty());
}

TEST_CASE("the floor above is cut over the room and the room's ceiling rises", "[core][doubleheight][build]")
{
    const BuildPlan plan = makeBuildPlan(gallery(6.2), {});
    const BuildPlan plain = makeBuildPlan(gallery(3.0), {});
    const RoomBuild& tall = plan.floors[0].rooms.at(0);
    const RoomBuild& low = plan.floors[0].rooms.at(1);
    const RoomBuild& upper = plan.floors[1].rooms.at(0);
    CHECK(tall.ceilingZ == Approx(6.2));
    CHECK(low.ceilingZ == Approx(3.0));
    CHECK(areaOf(tall.ceilingPolygons) == Approx(areaOf(plain.floors[0].rooms.at(0).ceilingPolygons)).margin(1e-6));
    const double opening = areaOf(plain.floors[0].rooms.at(0).polygons);
    CHECK(areaOf(plain.floors[1].rooms.at(0).polygons) - areaOf(upper.polygons) == Approx(opening).margin(0.05));
    CHECK(areaOf(plain.floors[1].rooms.at(0).ceilingPolygons) - areaOf(upper.ceilingPolygons) == Approx(opening).margin(0.05));
    CHECK(areaOf(plain.floors[0].slab.polygons) - areaOf(plan.floors[0].slab.polygons) == Approx(opening).margin(0.05));
    CHECK(areaOf(plain.floors[1].slab.polygons) == Approx(areaOf(plan.floors[1].slab.polygons)).margin(1e-6));
}

TEST_CASE("walls the floor above stands over keep the storey and the others rise to the ceiling", "[core][doubleheight][build]")
{
    const Project covered = house(6.2);
    const std::vector<DoubleHeightRoom> a = doubleHeightRooms(covered.plan);
    REQUIRE(a.size() == 1);
    CHECK(a[0].raisedWalls.empty());

    const Project p = house(6.2, 3.0);
    const std::vector<DoubleHeightRoom> rooms = doubleHeightRooms(p.plan);
    REQUIRE(rooms.size() == 1);
    CHECK(std::find(rooms[0].raisedWalls.begin(), rooms[0].raisedWalls.end(), "f1w1") != rooms[0].raisedWalls.end());
    CHECK(std::find(rooms[0].raisedWalls.begin(), rooms[0].raisedWalls.end(), "f1w2") != rooms[0].raisedWalls.end());
    CHECK(std::find(rooms[0].raisedWalls.begin(), rooms[0].raisedWalls.end(), "f1w4") != rooms[0].raisedWalls.end());
    CHECK(std::find(rooms[0].raisedWalls.begin(), rooms[0].raisedWalls.end(), "f1w3") == rooms[0].raisedWalls.end());

    const BuildPlan plan = makeBuildPlan(p, {});
    bool tall = false;
    bool storey = false;
    for (const WallSolid& solid : plan.floors[0].wallSolids) {
        tall = tall || std::fabs(solid.height - 6.2) < 1e-9;
        storey = storey || std::fabs(solid.height - 3.0) < 1e-9;
    }
    CHECK(tall);
    CHECK(storey);
}

TEST_CASE("a wall shared with another double height room is raised, one shared with a low room is not", "[core][doubleheight]")
{
    Project p = gallery(6.2);
    CHECK(doubleHeightRooms(p.plan).at(0).raisedWalls.empty());
    p.plan.floors[0].rooms[1].ceilingHeight = 6.2;
    const std::vector<DoubleHeightRoom> rooms = doubleHeightRooms(p.plan);
    REQUIRE(rooms.size() == 2);
    CHECK(rooms[0].raisedWalls == std::vector<Id>{"f1w7"});
    CHECK(rooms[1].raisedWalls == std::vector<Id>{"f1w7"});
    const std::optional<Plan> built = withDoubleHeight(p.plan);
    REQUIRE(built);
    CHECK(built->floors[0].walls[6].height == std::optional<double>(6.2));
    CHECK(built->floors[1].voids.size() == 2);
}

TEST_CASE("a wall with a height of its own is not raised", "[core][doubleheight]")
{
    Project p = house(6.2, 3.0);
    p.plan.floors[0].walls[0].height = 1.0;
    const std::vector<DoubleHeightRoom> rooms = doubleHeightRooms(p.plan);
    REQUIRE(rooms.size() == 1);
    CHECK(std::find(rooms[0].raisedWalls.begin(), rooms[0].raisedWalls.end(), "f1w1") == rooms[0].raisedWalls.end());
}

TEST_CASE("the opening has a gallery rail on its free edges and the room can turn it off", "[core][doubleheight][build]")
{
    Project p = gallery(6.2);
    const std::vector<DoubleHeightRoom> rooms = doubleHeightRooms(p.plan);
    REQUIRE(rooms.size() == 1);
    CHECK(rooms[0].raisedWalls.empty());
    CHECK(railParts(makeBuildPlan(p, {}), 1, "f1r1") == 1);

    p.plan.floors[0].rooms[0].galleryRailing = false;
    CHECK(railParts(makeBuildPlan(p, {}), 1, "f1r1") == 0);
    CHECK_FALSE(doubleHeightRooms(p.plan).at(0).opening.railing);

    p.plan.floors[0].rooms[0].galleryRailing = true;
    p.plan.floors[0].rooms[0].galleryRailingStyle = "posts_rails";
    const std::vector<DoubleHeightRoom> styled = doubleHeightRooms(p.plan);
    REQUIRE(styled.size() == 1);
    CHECK(styled[0].opening.railingStyle == "posts_rails");
    CHECK(railParts(makeBuildPlan(p, {}), 1, "f1r1") == 1);
}

TEST_CASE("rooms, items and walls of the floor above over the opening are reported", "[core][doubleheight][build]")
{
    Project p = house(6.2, 3.0);
    Item chair;
    chair.id = "it1";
    chair.x = 3.0;
    chair.y = 1.5;
    p.plan.floors[1].items.push_back(chair);
    Item hung = chair;
    hung.id = "it2";
    hung.onCeiling = true;
    p.plan.floors[1].items.push_back(hung);
    const std::vector<BuildProblem> problems = doubleHeightProblems(p.plan);
    CHECK(has(problems, "room_over_double_height", "f2r1"));
    CHECK(has(problems, "wall_over_double_height", "f2w1"));
    CHECK_FALSE(has(problems, "wall_over_double_height", "f2w3"));
    CHECK(has(problems, "item_over_double_height", "it1"));
    CHECK_FALSE(has(problems, "item_over_double_height", "it2"));
    for (const BuildProblem& problem : problems) {
        CHECK(problem.floor == "f2");
        CHECK(problem.severity == BuildSeverity::Warning);
    }
    CHECK(has(makeBuildPlan(p, {}).problems, "room_over_double_height", "f2r1"));
}

TEST_CASE("a floor above that does not reach the opening has nothing to report", "[core][doubleheight]")
{
    Project p = house(6.2, 3.0);
    p.plan.floors[1] = squareFloor(2, 0.0);
    p.plan.floors[1].points = {{"f2p1", 20.0, 20.0, 0.0}, {"f2p2", 26.0, 20.0, 0.0}, {"f2p3", 26.0, 26.0, 0.0}, {"f2p4", 20.0, 26.0, 0.0}};
    CHECK(doubleHeightProblems(p.plan).empty());
}

TEST_CASE("a sunken double height room counts its ceiling from its own floor", "[core][doubleheight]")
{
    Project p = house(6.5);
    p.plan.floors[0].rooms[0].levelOffset = -0.3;
    const std::vector<DoubleHeightRoom> rooms = doubleHeightRooms(p.plan);
    REQUIRE(rooms.size() == 1);
    CHECK(rooms[0].ceiling == Approx(6.2));
    const BuildPlan plan = makeBuildPlan(p, {});
    CHECK(plan.floors[0].rooms.at(0).floorZ == Approx(-0.3));
    CHECK(plan.floors[0].rooms.at(0).ceilingZ == Approx(6.2));
}

TEST_CASE("a plan with no tall room builds what it built before", "[core][doubleheight][build]")
{
    Project p = house(2.5);
    const BuildPlan low = makeBuildPlan(p, {});
    p.plan.floors[0].rooms[0].ceilingHeight.reset();
    const BuildPlan plain = makeBuildPlan(p, {});
    CHECK(holeCount(low.floors[0].slab.polygons) == 0);
    CHECK(holeCount(plain.floors[0].slab.polygons) == 0);
    for (const BuildPart& part : low.floorParts.at(1)) CHECK(part.kind != "void_railing");
}

TEST_CASE("a ceiling light in a double height room hangs from the real ceiling", "[core][doubleheight][build]")
{
    Project p = house(6.2);
    LightMarker lamp;
    lamp.id = "l1";
    lamp.room = "f1r1";
    lamp.x = 3.0;
    lamp.y = 3.0;
    lamp.z = 2.7;
    p.plan.floors[0].lights.push_back(lamp);
    LightMarker wall = lamp;
    wall.id = "l2";
    wall.kind = LightKind::Standing;
    wall.z = 1.0;
    p.plan.floors[0].lights.push_back(wall);
    const std::optional<Plan> built = withDoubleHeight(p.plan);
    REQUIRE(built);
    const std::vector<LightBuild> lights = floorLights(built->floors[0], 0.0);
    REQUIRE(lights.size() == 2);
    CHECK(lights[0].location.z == Approx(2.7 + 3.2));
    CHECK(lights[1].location.z == Approx(1.0));
}

TEST_CASE("ceiling items follow a room's new ceiling height and undo puts them back", "[core][doubleheight][commands]")
{
    Project p = house(3.0);
    p.plan.floors[0].rooms[0].ceilingHeight.reset();
    Item lamp;
    lamp.id = "it1";
    lamp.x = 3.0;
    lamp.y = 3.0;
    lamp.size = {0.4, 0.4, 0.5};
    lamp.onCeiling = true;
    lamp.room = "f1r1";
    lamp.z = 2.5;
    p.plan.floors[0].items.push_back(lamp);

    SetRoomCeilingCommand up("f1r1", 6.2);
    test::requireOk(up.apply(p));
    CHECK(p.plan.floors[0].items[0].z == Approx(5.7));
    up.undo(p);
    CHECK(p.plan.floors[0].items[0].z == Approx(2.5));
    CHECK_FALSE(p.plan.floors[0].rooms[0].ceilingHeight);

    SetRoomCeilingCommand tooTall("f1r1", 8.5);
    test::requireOk(tooTall.apply(p));
    CHECK(p.plan.floors[0].items[0].z == Approx(5.7));
}

TEST_CASE("the gallery rail is saved only when it is not the default and set by a command", "[core][doubleheight][commands]")
{
    Project p = house(6.2);
    const nlohmann::ordered_json plain = planToJson(p.plan);
    CHECK_FALSE(plain["floors"][0]["rooms"][0].contains("gallery_railing"));
    CHECK_FALSE(plain["floors"][0]["rooms"][0].contains("gallery_railing_style"));

    SetRoomGalleryCommand command("f1r1", false, std::string("posts_rails"));
    test::requireOk(command.apply(p));
    CHECK_FALSE(p.plan.floors[0].rooms[0].galleryRailing);
    CHECK(p.plan.floors[0].rooms[0].galleryRailingStyle == std::optional<std::string>("posts_rails"));
    const nlohmann::ordered_json json = planToJson(p.plan);
    CHECK(json["floors"][0]["rooms"][0]["gallery_railing"] == false);
    CHECK(json["floors"][0]["rooms"][0]["gallery_railing_style"] == "posts_rails");
    CHECK(test::schemaProblem("plan.schema.json", nlohmann::json::parse(json.dump())).empty());
    const PlanRead back = planFromJson(json);
    test::requireOk(back.status);
    CHECK(back.plan == p.plan);
    command.undo(p);
    CHECK(p.plan.floors[0].rooms[0].galleryRailing);
    CHECK_FALSE(p.plan.floors[0].rooms[0].galleryRailingStyle);

    const Plan before = p.plan;
    CHECK(SetRoomGalleryCommand("f1r1", true, std::string("no_such_style")).apply(p).code == ErrorCode::InvalidValue);
    CHECK(SetRoomGalleryCommand("f9r9", true, std::nullopt).apply(p).code == ErrorCode::NotFound);
    CHECK(p.plan == before);
    test::requireOk(SetRoomGalleryCommand("f1r1", true, std::string()).apply(p));
    CHECK_FALSE(p.plan.floors[0].rooms[0].galleryRailingStyle);
}

TEST_CASE("the slab leaves out the band of a wall that rises through it", "[core][doubleheight][build]")
{
    const Project p = house(6.2, 3.0);
    const BuildPlan plan = makeBuildPlan(p, {});
    const auto inSlab = [&](const BuildPlan& built, Vec2 world) {
        for (const WorldPolygon& poly : built.floors[0].slab.polygons) {
            if (!insidePolygon(world, poly.outline)) continue;
            bool inHole = false;
            for (const std::vector<Vec2>& hole : poly.holes) inHole = inHole || insidePolygon(world, hole);
            if (!inHole) return true;
        }
        return false;
    };
    // The raised wall f1w1 runs along y = 0 and nothing stands over it; f1w3 is under the floor above.
    CHECK_FALSE(inSlab(plan, planToWorld({3.0, 0.05})));
    CHECK(inSlab(plan, planToWorld({3.0, 5.95})));
    const BuildPlan plain = makeBuildPlan(house(3.0, 3.0), {});
    CHECK(inSlab(plain, planToWorld({3.0, 0.05})));

    // A wall set taller than its storey rises through the slab where no floor stands over it, and is held to the
    // ceiling, so the slab covers it, where the floor above does.
    Project tall = house(3.0, 3.0);
    tall.plan.floors[0].walls[0].height = 4.0;
    CHECK_FALSE(inSlab(makeBuildPlan(tall, {}), planToWorld({3.0, 0.05})));
    Project covered = house(3.0);
    covered.plan.floors[0].walls[0].height = 4.0;
    CHECK(inSlab(makeBuildPlan(covered, {}), planToWorld({3.0, 0.05})));
}

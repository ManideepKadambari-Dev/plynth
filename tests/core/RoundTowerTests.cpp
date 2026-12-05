#include "BuildFixtures.h"
#include "RoomFixtures.h"
#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/BuildGeometry.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/Geometry.h>
#include <plynth/core/Rooms.h>
#include <plynth/core/RoundTowers.h>
#include <plynth/core/Storeys.h>
#include <plynth/core/Trim.h>
#include <plynth/core/WallGeometry.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// A new project with no default materials and the given number of floors.
Project towerProject(int floors)
{
    Project p = makeNewProject();
    test::clearMaterialDefaults(p);
    for (int k = 1; k < floors; ++k) {
        Floor f;
        f.id = "up" + std::to_string(k + 1);
        f.name = "Floor " + std::to_string(k + 1);
        p.plan.floors.push_back(std::move(f));
    }
    return p;
}

// A tower over the floors of a project from the first to the floor at index last.
RoundTower towerOver(const Project& p, std::size_t last, double radius = 3.0, int arcs = 4)
{
    RoundTower tower;
    tower.centre = {5.0, 4.0};
    tower.radius = radius;
    tower.thickness = 0.3;
    tower.arcs = arcs;
    tower.fromFloor = p.plan.floors.front().id;
    tower.toFloor = p.plan.floors[last].id;
    return tower;
}

// The horizontal distance of a world point from a plan position.
double fromCentre(const Vec3& p, const PlanXY& planCentre)
{
    return std::hypot(p.x - planCentre.x, p.y + planCentre.y);
}

// The tower walls of a floor, in the order the command added them.
std::vector<const Wall*> towerWalls(const Floor& floor, const RoundTowerFloorIds& ids)
{
    std::vector<const Wall*> out;
    for (const Id& id : ids.walls) out.push_back(findWall(floor, id));
    return out;
}


// Says whether a ring turns one way only, with no inward step, whichever way it runs.
bool convex(const std::vector<Vec2>& ring)
{
    const double sign = signedArea(ring) > 0.0 ? 1.0 : -1.0;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec2 a = ring[i];
        const Vec2 b = ring[(i + 1) % ring.size()];
        const Vec2 c = ring[(i + 2) % ring.size()];
        const double turn = (b.x - a.x) * (c.y - b.y) - (b.y - a.y) * (c.x - b.x);
        if (sign * turn < -1e-9) return false;
    }
    return true;
}
}

TEST_CASE("a round tower is refused for numbers or floors out of range", "[core][tower]")
{
    const Project p = towerProject(2);
    const RoundTower good = towerOver(p, 1);
    test::requireOk(checkRoundTower(good, p.plan));

    const auto refused = [&](RoundTower tower, ErrorCode code) {
        const Status s = checkRoundTower(tower, p.plan);
        INFO(s.message);
        CHECK(s.code == code);
        CHECK_FALSE(s.message.empty());
    };
    RoundTower t = good;
    t.radius = 0.4;
    refused(t, ErrorCode::InvalidValue);
    t.radius = 51.0;
    refused(t, ErrorCode::InvalidValue);
    t.radius = std::numeric_limits<double>::quiet_NaN();
    refused(t, ErrorCode::InvalidValue);
    t = good;
    t.centre.x = std::numeric_limits<double>::infinity();
    refused(t, ErrorCode::InvalidValue);
    t = good;
    t.thickness = 0.0;
    refused(t, ErrorCode::InvalidValue);
    t.thickness = 3.0;
    refused(t, ErrorCode::InvalidValue);
    t = good;
    t.arcs = 1;
    refused(t, ErrorCode::InvalidValue);
    t.arcs = 17;
    refused(t, ErrorCode::InvalidValue);
    t = good;
    t.toFloor = "nowhere";
    refused(t, ErrorCode::NotFound);
    t = good;
    t.fromFloor = good.toFloor;
    t.toFloor = good.fromFloor;
    refused(t, ErrorCode::InvalidValue);
}

TEST_CASE("a refused round tower changes nothing", "[core][tower]")
{
    Project p = towerProject(2);
    const Project before = p;
    RoundTower tower = towerOver(p, 1);
    tower.arcs = 40;
    AddRoundTowerCommand add(tower);
    CHECK_FALSE(add.apply(p).ok());
    CHECK(p == before);
    CHECK(add.added().empty());
}

TEST_CASE("the walls of a tower are arcs of its circle for every number of arcs", "[core][tower]")
{
    for (int arcs = kMinTowerArcs; arcs <= kMaxTowerArcs; ++arcs) {
        INFO(arcs << " arcs");
        RoundTower tower;
        tower.centre = {-2.5, 7.25};
        tower.radius = 4.0;
        tower.arcs = arcs;
        const std::vector<PlanXY> points = roundTowerPoints(tower);
        REQUIRE(points.size() == static_cast<std::size_t>(arcs));
        CHECK(points[0].x == Approx(-2.5).margin(1e-12));
        CHECK(points[0].y == Approx(7.25 - 4.0).margin(1e-12));
        const double bulge = roundTowerBulge(tower);
        CHECK(bulge < 0.0);
        for (std::size_t k = 0; k < points.size(); ++k) {
            const PlanXY a = points[k];
            const PlanXY b = points[(k + 1) % points.size()];
            const WallCurve curve = curveBetween({a.x, a.y}, {b.x, b.y}, bulge);
            REQUIRE(curve.curved);
            CHECK(curve.centre.x == Approx(-2.5).margin(1e-9));
            CHECK(curve.centre.y == Approx(7.25).margin(1e-9));
            CHECK(curve.radius == Approx(4.0).margin(1e-9));
            CHECK(curve.length == Approx(2.0 * std::numbers::pi * 4.0 / arcs).margin(1e-9));
        }
    }
}

TEST_CASE("a round tower adds points, curved walls and a room on each floor of its range in one step", "[core][tower]")
{
    Project p = towerProject(3);
    const Project before = p;
    const RoundTower tower = towerOver(p, 1);
    AddRoundTowerCommand add(tower);
    test::requireOk(add.apply(p));
    test::requirePlanValid(p.plan);
    CHECK(add.floorId() == tower.fromFloor);

    const std::vector<RoundTowerFloorIds> ids = add.added();
    REQUIRE(ids.size() == 2);
    for (std::size_t i = 0; i < 2; ++i) {
        const Floor& floor = p.plan.floors[i];
        const RoundTowerFloorIds& own = ids[i];
        CHECK(own.floor == floor.id);
        REQUIRE(own.points.size() == 4);
        REQUIRE(own.walls.size() == 4);
        for (const Id& id : own.points) {
            const Point* point = findPoint(floor, id);
            REQUIRE(point);
            CHECK(std::hypot(point->x - 5.0, point->y - 4.0) == Approx(3.0).margin(1e-9));
        }
        for (const Wall* wall : towerWalls(floor, own)) {
            REQUIRE(wall);
            CHECK(wall->thickness == 0.3);
            const WallCurve curve = wallCurve(floor, *wall);
            CHECK(curve.curved);
            CHECK(curve.centre.x == Approx(5.0).margin(1e-9));
            CHECK(curve.centre.y == Approx(4.0).margin(1e-9));
        }
        const Room* room = findRoom(floor, own.room);
        REQUIRE(room);
        CHECK(room->walls == own.walls);
        const RoomShape shape = roomShape(floor, *room);
        CHECK(shape.closed);
        CHECK(shape.area == Approx(std::numbers::pi * 2.85 * 2.85).epsilon(0.01));
    }
    CHECK(p.plan.floors[2] == before.plan.floors[2]);
    CHECK(ids[0].points != ids[1].points);

    add.undo(p);
    CHECK(p == before);
    test::requireOk(add.apply(p));
    CHECK(add.added() == ids);
    add.undo(p);
    CHECK(p == before);
}

TEST_CASE("an opening on a curved wall carries the wall's circle and one on a straight wall does not", "[core][tower][curve]")
{
    Project p = towerProject(1);
    AddRoundTowerCommand add(towerOver(p, 0));
    test::requireOk(add.apply(p));
    Floor& floor = p.plan.floors[0];
    test::addPoint(floor, "pa", 12.0, 0.0);
    test::addPoint(floor, "pb", 16.0, 0.0);
    test::addWall(floor, "wstraight", "pa", "pb", 0.2);

    Opening curved;
    curved.id = "ocurved";
    curved.wall = add.added()[0].walls[1];
    curved.type = OpeningType::Window;
    curved.width = 1.0;
    curved.height = 1.2;
    curved.sill = 0.9;
    curved.offset = wallCurve(floor, *findWall(floor, curved.wall)).length / 2.0;
    Opening straight = curved;
    straight.id = "ostraight";
    straight.wall = "wstraight";
    straight.offset = 2.0;

    const OpeningBuildResult onCurve = openingBuild(floor, curved, 0.0);
    test::requireOk(onCurve.status);
    CHECK(onCurve.opening.curved);
    REQUIRE(onCurve.opening.curve.has_value());
    CHECK(onCurve.opening.curve->centre.x == Approx(5.0).margin(1e-9));
    CHECK(onCurve.opening.curve->centre.y == Approx(-4.0).margin(1e-9));
    CHECK(onCurve.opening.curve->radius == Approx(3.0).margin(1e-9));
    const Vec2 c = onCurve.opening.centre;
    CHECK(std::hypot(c.x - 5.0, c.y + 4.0) == Approx(3.0).margin(1e-9));

    const OpeningBuildResult onStraight = openingBuild(floor, straight, 0.0);
    test::requireOk(onStraight.status);
    CHECK_FALSE(onStraight.opening.curved);
    CHECK_FALSE(onStraight.opening.curve.has_value());
}

TEST_CASE("the build job gives the circle of openings on curved walls only", "[core][tower][curve]")
{
    Project p = towerProject(1);
    AddRoundTowerCommand add(towerOver(p, 0));
    test::requireOk(add.apply(p));
    Floor& floor = p.plan.floors[0];
    Opening window;
    window.id = "owin";
    window.wall = add.added()[0].walls[2];
    window.type = OpeningType::Window;
    window.width = 1.0;
    window.height = 1.2;
    window.sill = 0.9;
    window.offset = 2.0;
    floor.openings.push_back(window);
    test::addPoint(floor, "pa", 12.0, 0.0);
    test::addPoint(floor, "pb", 16.0, 0.0);
    test::addWall(floor, "wstraight", "pa", "pb", 0.2);
    Opening flat = window;
    flat.id = "oflat";
    flat.wall = "wstraight";
    floor.openings.push_back(flat);

    const BuildPlan plan = makeBuildPlan(p, {});
    const Json job = makeBuildJob(p, plan, BuildSettings{}, "@PROJECT@", "tower", "@PROJECT@/build/result.json");
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
    const Json& openings = job["params"]["floors"][0]["openings"];
    REQUIRE(openings.size() == 2);
    for (const Json& o : openings) {
        if (o["id"] == "owin") {
            REQUIRE(o.contains("curve"));
            CHECK(o["curve"]["centre"][0].get<double>() == Approx(5.0).margin(1e-9));
            CHECK(o["curve"]["centre"][1].get<double>() == Approx(-4.0).margin(1e-9));
            CHECK(o["curve"]["radius"].get<double>() == Approx(3.0).margin(1e-9));
        } else {
            CHECK_FALSE(o.contains("curve"));
        }
    }
}

TEST_CASE("a three storey round tower with windows, cladding and a dome builds clean", "[core][tower]")
{
    Project p = towerProject(3);
    p.plan.roof.type = "dome";
    const RoundTower tower = towerOver(p, 2);
    AddRoundTowerCommand add(tower);
    test::requireOk(add.apply(p));
    const double inner = tower.radius - tower.thickness / 2.0;
    const double outer = tower.radius + tower.thickness / 2.0;

    for (std::size_t i = 0; i < 3; ++i) {
        Floor& floor = p.plan.floors[i];
        const RoundTowerFloorIds& own = add.added()[i];
        for (std::size_t k = 0; k < own.walls.size(); ++k) {
            Opening o;
            o.id = "o" + std::to_string(i) + "w" + std::to_string(k);
            o.wall = own.walls[k];
            o.offset = wallCurve(floor, *findWall(floor, o.wall)).length / 2.0;
            if (i == 0 && k == 2) {
                o.type = OpeningType::Door;
                o.width = 0.9;
                o.height = 2.1;
            } else {
                o.type = OpeningType::Window;
                o.width = 0.9;
                o.height = 1.2;
                o.sill = 0.9;
            }
            floor.openings.push_back(o);
        }
    }
    CladdingZone zone;
    zone.id = "cz1";
    zone.side = WallSide::Left;
    zone.start = 0.2;
    zone.end = 1.2;
    zone.bottom = 0.0;
    zone.top = 0.8;
    zone.depth = 0.05;
    zone.material = "stone";
    findWall(p.plan.floors[0], add.added()[0].walls[0])->cladding.push_back(zone);
    test::requirePlanValid(p.plan);

    const BuildPlan plan = makeBuildPlan(p, {});
    for (const BuildProblem& problem : plan.problems) {
        INFO(problem.code << ": " << problem.message);
        CHECK(problem.severity != BuildSeverity::Error);
        CHECK(problem.code != "cladding_outside_wall");
    }
    REQUIRE(plan.floors.size() == 3);
    for (std::size_t i = 0; i < 3; ++i) {
        INFO("floor " << i);
        CHECK(plan.floors[i].rooms.size() == 1);
        CHECK(plan.floors[i].openings.size() == 4);
        for (const OpeningBuild& o : plan.floors[i].openings) {
            CHECK(o.curve.has_value());
            CHECK(std::isfinite(o.centre.x));
        }
        REQUIRE(i < plan.finish.size());
        bool skirting = false;
        for (const TrimBuild& trim : plan.finish[i].trim) {
            for (const Sweep& sweep : trim.sweeps) {
                for (const std::vector<Vec3>& section : sweep.sections) {
                    for (const Vec3& q : section) {
                        REQUIRE(std::isfinite(q.x));
                        REQUIRE(std::isfinite(q.y));
                        REQUIRE(std::isfinite(q.z));
                        const double d = fromCentre(q, tower.centre);
                        if (trim.kind == TrimKind::Skirting || trim.kind == TrimKind::Cornice) {
                            CHECK(d <= inner + 1e-3);
                            CHECK(d >= inner - 0.2);
                        } else {
                            CHECK(d >= inner - 0.2);
                            CHECK(d <= outer + 0.2);
                        }
                    }
                }
            }
            if (trim.kind == TrimKind::Skirting && !trim.sweeps.empty()) skirting = true;
        }
        CHECK(skirting);
    }
    REQUIRE_FALSE(plan.floors[2].roofs.empty());
    CHECK(plan.floors[2].roofs[0].type == "dome");

    bool clad = false;
    for (const BuildPart& part : plan.floorParts[0]) {
        if (part.kind != "cladding") continue;
        clad = true;
        for (const PartFace& face : part.faces) {
            for (const Vec3& q : face.outline) {
                const double d = fromCentre(q, tower.centre);
                CHECK(d >= outer - 1e-3);
                CHECK(d <= outer + zone.depth + 1e-3);
            }
        }
    }
    CHECK(clad);
}

TEST_CASE("the arcs of a round tower meet face to face, with no post standing out at a join", "[core][tower][curve]")
{
    for (const int arcs : {2, 3, 4, 8, 16}) {
        for (const double radius : {0.8, 3.0}) {
            INFO(arcs << " arcs, radius " << radius);
            Project p = towerProject(1);
            AddRoundTowerCommand add(towerOver(p, 0, radius, arcs));
            test::requireOk(add.apply(p));
            const Floor& floor = p.plan.floors[0];

            // The footprint holds the tower's room as well, so it is one disc with no hole. The 1e-6 allows for the
            // rounding of the polygon clipping.
            const std::vector<PlanArea> footprint = floorFootprint(floor);
            REQUIRE(footprint.size() == 1);
            CHECK(convex(footprint[0].outline));
            CHECK(footprint[0].holes.empty());
            for (const Vec2& q : footprint[0].outline) {
                CHECK(std::hypot(q.x - 5.0, q.y - 4.0) >= radius + 0.15 - 1e-6);
            }

            // The walls alone are a ring whose inner face turns one way only too.
            const std::vector<WallSolid> solids = wallSolids(floor);
            REQUIRE(solids.size() == 1);
            CHECK(convex(solids[0].outline.points));
            REQUIRE(solids[0].holes.size() == 1);
            CHECK(convex(solids[0].holes[0].points));

            // Each arc's own outline ends square across the wall at its two points. Between them the faces are
            // straight segments, so a face corner lies at most half the wall over the cosine of half a segment
            // from the centre line.
            const double slack = 0.15 / std::cos(kArcMaxSegmentAngle / 2.0);
            for (const Wall& wall : floor.walls) {
                const std::vector<std::vector<Vec2>> bands = wallOutline(floor, wall);
                REQUIRE(bands.size() == 1);
                for (const Vec2& q : bands[0]) {
                    const double r = std::hypot(q.x - 5.0, q.y - 4.0);
                    CHECK(r >= radius - slack - 1e-6);
                    CHECK(r <= (radius + 0.15) / std::cos(kArcMaxSegmentAngle / 2.0) + 1e-9);
                }
            }
        }
    }
}

TEST_CASE("straight walls that run on in line keep their plain ends", "[core][tower][curve]")
{
    Project p = makeNewProject();
    Floor& floor = p.plan.floors[0];
    floor.points.push_back(Point{"a", 0.0, 0.0});
    floor.points.push_back(Point{"b", 3.0, 0.0});
    floor.points.push_back(Point{"c", 6.0, 0.0});
    Wall first;
    first.id = "w1";
    first.from = "a";
    first.to = "b";
    first.thickness = 0.2;
    Wall second = first;
    second.id = "w2";
    second.from = "b";
    second.to = "c";
    floor.walls = {first, second};
    const std::vector<std::vector<Vec2>> bands = wallOutline(floor, floor.walls[0]);
    REQUIRE(bands.size() == 1);
    double reach = -1e9;
    for (const Vec2& q : bands[0]) reach = std::max(reach, q.x);
    CHECK(reach == Approx(3.1).margin(1e-9));
}

TEST_CASE("a straight wall that runs on in line into a curved wall keeps its plain end", "[core][tower][curve]")
{
    Project p = makeNewProject();
    Floor& floor = p.plan.floors[0];
    floor.points = {Point{"a", 0.0, 0.0}, Point{"b", 3.0, 0.0}, Point{"c", 3.0, 4.0}};
    Wall straight;
    straight.id = "w1";
    straight.from = "a";
    straight.to = "b";
    straight.thickness = 0.2;
    Wall bent = straight;
    bent.id = "w2";
    bent.from = "b";
    bent.to = "c";
    // A half circle that leaves b along the straight wall, whichever side the sign of the bulge puts it on.
    bent.bulge = tangentAlong(curveBetween({3.0, 0.0}, {3.0, 4.0}, 2.0), 0.0).x > 0.0 ? 2.0 : -2.0;
    floor.walls = {straight, bent};
    REQUIRE(tangentAlong(wallCurve(floor, floor.walls[1]), 0.0).x == Approx(1.0).margin(1e-9));

    const std::vector<std::vector<Vec2>> bands = wallOutline(floor, floor.walls[0]);
    REQUIRE(bands.size() == 1);
    double reach = -1e9;
    for (const Vec2& q : bands[0]) reach = std::max(reach, q.x);
    CHECK(reach == Approx(3.1).margin(1e-9));
}

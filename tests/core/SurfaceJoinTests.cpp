#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildGeometry.h>
#include <plynth/core/BuildJob.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <cmath>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// The square floor with room r<n> on its four walls, its points and walls numbered from first.
Floor squareStorey(const std::string& id, int first)
{
    Floor f = test::squareFloorWithWalls();
    f.id = id;
    f.name = id;
    for (std::size_t i = 0; i < f.points.size(); ++i) f.points[i].id = "p" + std::to_string(first + static_cast<int>(i));
    for (std::size_t i = 0; i < f.walls.size(); ++i) {
        Wall& w = f.walls[i];
        w.id = "w" + std::to_string(first + static_cast<int>(i));
        w.from = "p" + std::to_string(first + static_cast<int>(i));
        w.to = "p" + std::to_string(first + static_cast<int>((i + 1) % 4));
    }
    Room r;
    r.id = "r" + std::to_string(first);
    for (const Wall& w : f.walls) r.walls.push_back(w.id);
    f.rooms.push_back(r);
    return f;
}

// A house of two storeys of the same square, one over the other.
Project twoStoreySquare()
{
    Project p = makeNewProject();
    p.plan.floors[0] = squareStorey("f1", 1);
    p.plan.floors.push_back(squareStorey("f2", 5));
    return p;
}

// The build job's params of a project.
Json jobParams(const Project& project)
{
    test::TempDir tmp("surface-join");
    const BuildPlan plan = makeBuildPlan(project, {});
    const Json job = makeBuildJob(project, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    INFO(test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump())));
    REQUIRE(test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump())).empty());
    return job["params"];
}

}

TEST_CASE("the slab between two storeys takes the outside wall's slot and is flush with both walls", "[core][build][uvjoin]") {
    const Json params = jobParams(twoStoreySquare());
    const Json& slab = params["floors"][0]["slab"];
    REQUIRE(slab["polygons"].size() == 1);
    REQUIRE(slab["side_faces"].size() == 1);
    const Json& outline = slab["side_faces"][0]["outline"];
    REQUIRE(outline.size() == slab["polygons"][0]["outline"].size());
    const std::string wallSlot = params["floors"][0]["wall_solids"][0]["outline"]["edges"][0]["slot"];
    for (const Json& face : outline) {
        REQUIRE(face["flush_bottom"] == true);
        REQUIRE(face["flush_top"] == true);
        REQUIRE(face["slot"] == wallSlot);
    }
}

TEST_CASE("the slab of the top storey is flush with the walls below only", "[core][build][uvjoin]") {
    const Json params = jobParams(twoStoreySquare());
    const Json& slab = params["floors"][1]["slab"];
    if (slab["polygons"].empty()) return;
    for (const Json& face : slab["side_faces"][0]["outline"]) {
        REQUIRE(face["flush_bottom"] == true);
        REQUIRE(face["flush_top"] == false);
    }
}

TEST_CASE("an upper storey set back from the walls below meets no slab edge face from above", "[core][build][uvjoin]") {
    Project p = twoStoreySquare();
    for (Wall& w : p.plan.floors[1].walls) w.thickness = 0.1;
    const Json params = jobParams(p);
    const Json& slab = params["floors"][0]["slab"];
    REQUIRE(slab["side_faces"].size() == slab["polygons"].size());
    for (const Json& face : slab["side_faces"][0]["outline"]) {
        REQUIRE(face["flush_bottom"] == true);
        REQUIRE(face["flush_top"] == false);
    }
}

namespace {

// The u a point of the line under ring edge i would take: the edge's u plus how far the point lies along the edge.
double uAt(const WallRing& ring, std::size_t i, Vec2 point)
{
    const Vec2 a = ring.points[i];
    const Vec2 b = ring.points[(i + 1) % ring.points.size()];
    const double length = distance(a, b);
    return ring.edges[i].u + ((point.x - a.x) * (b.x - a.x) + (point.y - a.y) * (b.y - a.y)) / length;
}

// How many corners of a ring the u runs on across: the next edge starts with the u this one ends with.
int corners(const WallRing& ring)
{
    int found = 0;
    const std::size_t n = ring.points.size();
    for (std::size_t i = 0; i < n; ++i) {
        const double end = ring.edges[i].u + distance(ring.points[i], ring.points[(i + 1) % n]);
        if (std::fabs(ring.edges[(i + 1) % n].u - end) < 1e-9) ++found;
    }
    return found;
}

// The edges of a ring that lie on the world line y = value and run along x.
std::vector<std::size_t> edgesOnLine(const WallRing& ring, double y)
{
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < ring.points.size(); ++i) {
        const Vec2 a = ring.points[i];
        const Vec2 b = ring.points[(i + 1) % ring.points.size()];
        if (std::fabs(a.y - y) < 1e-6 && std::fabs(b.y - y) < 1e-6) out.push_back(i);
    }
    return out;
}

// A floor with a T junction: w1 and w2 in one line along plan y = 0, w3 the stem from their joint to plan y = 3.
Project tJunctionProject()
{
    Project p = makeNewProject();
    Floor& f = p.plan.floors[0];
    f.points = {{"p1", 0.0, 0.0, 0.0}, {"p2", 4.0, 0.0, 0.0}, {"p3", 8.0, 0.0, 0.0}, {"p4", 4.0, 3.0, 0.0}};
    const char* ends[3][2] = {{"p1", "p2"}, {"p2", "p3"}, {"p2", "p4"}};
    f.walls.clear();
    for (int i = 0; i < 3; ++i) {
        Wall w;
        w.id = "w" + std::to_string(i + 1);
        w.from = ends[i][0];
        w.to = ends[i][1];
        w.thickness = i == 2 ? 0.12 : 0.3;
        f.walls.push_back(w);
    }
    return p;
}

}

TEST_CASE("u runs on round the outside and the inside corners of a room's walls", "[core][build][uvjoin]") {
    const BuildPlan plan = makeBuildPlan(twoStoreySquare(), {});
    const WallSolid& solid = plan.floors[0].wallSolids.at(0);
    // A closed ring has one seam at most, where its walk comes back to its start.
    REQUIRE(corners(solid.outline) >= static_cast<int>(solid.outline.points.size()) - 1);
    REQUIRE(solid.holes.size() == 1);
    REQUIRE(corners(solid.holes[0]) >= static_cast<int>(solid.holes[0].points.size()) - 1);
}

TEST_CASE("faces on one line share u across a T junction", "[core][build][uvjoin]") {
    const BuildPlan plan = makeBuildPlan(tJunctionProject(), {});
    REQUIRE(plan.floors[0].wallSolids.size() == 1);
    const WallRing& ring = plan.floors[0].wallSolids[0].outline;
    // World y = 0.15 is the outside face of the through wall, y = -0.15 its face either side of the stem.
    for (const double y : {0.15, -0.15}) {
        INFO("line y " << y);
        const std::vector<std::size_t> on = edgesOnLine(ring, y);
        REQUIRE(on.size() >= 2);
        const Vec2 probe{4.0, y};
        for (std::size_t k = 1; k < on.size(); ++k) {
            REQUIRE(uAt(ring, on[k], probe) == Approx(uAt(ring, on[0], probe)).margin(1e-9));
        }
    }
    // The stem's faces run on from the through wall's face at the first inside corner. The face past the stem keeps
    // the line's u, so the ring has two seams at most: there and where its walk comes back to its start.
    REQUIRE(corners(ring) >= static_cast<int>(ring.points.size()) - 2);
}

TEST_CASE("the outside faces of two storeys share u, and so does the slab edge between them", "[core][build][uvjoin]") {
    const Project project = twoStoreySquare();
    const BuildPlan plan = makeBuildPlan(project, {});
    const WallRing& lower = plan.floors[0].wallSolids.at(0).outline;
    const WallRing& upper = plan.floors[1].wallSolids.at(0).outline;
    for (std::size_t i = 0; i < lower.points.size(); ++i) {
        const Vec2 a = lower.points[i];
        const Vec2 b = lower.points[(i + 1) % lower.points.size()];
        const Vec2 middle{(a.x + b.x) / 2.0, (a.y + b.y) / 2.0};
        bool matched = false;
        for (std::size_t j = 0; j < upper.points.size(); ++j) {
            const Vec2 p = upper.points[j];
            const Vec2 q = upper.points[(j + 1) % upper.points.size()];
            if (distance(a, p) < 1e-9 && distance(b, q) < 1e-9) {
                REQUIRE(uAt(upper, j, middle) == Approx(uAt(lower, i, middle)).margin(1e-9));
                matched = true;
            }
        }
        REQUIRE(matched);
    }

    const Json params = jobParams(project);
    const Json& slab = params["floors"][0]["slab"];
    const Json& ring = slab["polygons"][0]["outline"];
    const Json& faces = slab["side_faces"][0]["outline"];
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec2 a{ring[i][0].get<double>(), ring[i][1].get<double>()};
        bool matched = false;
        for (std::size_t j = 0; j < lower.points.size(); ++j) {
            const Vec2 p = lower.points[j];
            const Vec2 q = lower.points[(j + 1) % lower.points.size()];
            const double across = (a.x - p.x) * (q.y - p.y) - (a.y - p.y) * (q.x - p.x);
            const Vec2 b{ring[(i + 1) % ring.size()][0].get<double>(), ring[(i + 1) % ring.size()][1].get<double>()};
            const double turn = (b.x - a.x) * (q.y - p.y) - (b.y - a.y) * (q.x - p.x);
            const double same = (b.x - a.x) * (q.x - p.x) + (b.y - a.y) * (q.y - p.y);
            if (std::fabs(across) > 1e-6 || std::fabs(turn) > 1e-6 || same <= 0.0) continue;
            REQUIRE(faces[i]["u"].get<double>() == Approx(uAt(lower, j, a)).margin(1e-9));
            matched = true;
        }
        REQUIRE(matched);
    }
}

TEST_CASE("wall u is the same however often the plan is built", "[core][build][uvjoin]") {
    const Project project = twoStoreySquare();
    REQUIRE(makeBuildPlan(project, {}).floors == makeBuildPlan(project, {}).floors);
    Floor alone = project.plan.floors[0];
    for (const WallSolid& solid : wallSolids(alone)) {
        for (const WallEdge& e : solid.outline.edges) REQUIRE(e.u == 0.0);
    }
}

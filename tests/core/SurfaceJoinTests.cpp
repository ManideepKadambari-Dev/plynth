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


TEST_CASE("wall u is the same however often the plan is built", "[core][build][uvjoin]") {
    const Project project = twoStoreySquare();
    REQUIRE(makeBuildPlan(project, {}).floors == makeBuildPlan(project, {}).floors);
    Floor alone = project.plan.floors[0];
    for (const WallSolid& solid : wallSolids(alone)) {
        for (const WallEdge& e : solid.outline.edges) REQUIRE(e.u == 0.0);
    }
}

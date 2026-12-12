#include "BuildFixtures.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildGeometry.h>
#include <plynth/core/Collision.h>
#include <plynth/core/Facade.h>
#include <plynth/core/FacadeTrim.h>
#include <plynth/core/Kit.h>
#include <plynth/core/Build.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/Rooms.h>
#include <plynth/core/Storeys.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/WallSlope.h>
#include <plynth/core/commands/ShapeCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using Catch::Approx;

namespace {

// The square room with room r1, wall w1 leaning and with a batter.
Floor squareWith(double lean, double batter)
{
    Floor f = squareFloorWithWalls();
    Room r;
    r.id = "r1";
    r.walls = {"w1", "w2", "w3", "w4"};
    f.rooms.push_back(r);
    f.walls[0].lean = lean;
    f.walls[0].batter = batter;
    return f;
}

double degrees(double value)
{
    return value * std::numbers::pi / 180.0;
}

// Every ring of the solids.
std::vector<const WallRing*> ringsOf(const std::vector<WallSolid>& solids)
{
    std::vector<const WallRing*> out;
    for (const WallSolid& s : solids) {
        out.push_back(&s.outline);
        for (const WallRing& h : s.holes) out.push_back(&h);
    }
    return out;
}

// The slope of the points of every edge of a wall and side.
std::vector<Vec2> slopesOn(const std::vector<WallSolid>& solids, const Id& wall, WallSide side)
{
    std::vector<Vec2> out;
    for (const WallRing* ring : ringsOf(solids)) {
        for (std::size_t i = 0; i < ring->edges.size(); ++i) {
            const WallEdge& e = ring->edges[i];
            if (e.wall != wall || !e.side || *e.side != side || ring->slope.size() != ring->points.size()) continue;
            out.push_back(ring->slope[i]);
            out.push_back(ring->slope[(i + 1) % ring->points.size()]);
        }
    }
    return out;
}

}

TEST_CASE("an upright plan has no slope anywhere", "[slope]") {
    const Floor f = squareWith(0.0, 0.0);
    CHECK_FALSE(floorHasSlopedWalls(f));
    for (const WallRing* ring : ringsOf(wallSolids(f))) CHECK(ring->slope.empty());
    CHECK(slopedWallProblems(f).empty());
}

TEST_CASE("a leaning wall moves the corners of both its faces toward its right side", "[slope]") {
    const Floor f = squareWith(10.0, 0.0);
    CHECK(floorHasSlopedWalls(f));
    const std::vector<WallSolid> solids = wallSolids(f);
    REQUIRE(solids.size() == 1);
    const double tilt = std::tan(degrees(10.0));
    // w1 runs east on the plan, so its right side is plan +y, world -y.
    for (const WallSide side : {WallSide::Right, WallSide::Left}) {
        const std::vector<Vec2> found = slopesOn(solids, "w1", side);
        REQUIRE(found.size() >= 2);
        for (const Vec2& v : found) {
            CHECK(v.x == Approx(0.0).margin(1e-9));
            CHECK(v.y == Approx(-tilt).margin(1e-9));
        }
    }
    for (const Vec2& v : slopesOn(solids, "w3", WallSide::Right)) {
        CHECK(v.x == Approx(0.0).margin(1e-9));
        CHECK(v.y == Approx(0.0).margin(1e-9));
    }
}

TEST_CASE("a negative lean moves the top toward the left side", "[slope]") {
    const Floor f = squareWith(-10.0, 0.0);
    const std::vector<WallSolid> solids = wallSolids(f);
    for (const Vec2& v : slopesOn(solids, "w1", WallSide::Right)) CHECK(v.y == Approx(std::tan(degrees(10.0))).margin(1e-9));
}

TEST_CASE("a batter pulls both faces in by the batter at the wall's height", "[slope]") {
    const Floor f = squareWith(0.0, 0.05);
    const std::vector<WallSolid> solids = wallSolids(f);
    const double height = wallHeight(f, f.walls[0]);
    // Right face (the room side) moves toward the wall's middle, which is world +y there; the left face moves -y.
    for (const Vec2& v : slopesOn(solids, "w1", WallSide::Right)) CHECK(v.y == Approx(0.05 / height).margin(1e-9));
    for (const Vec2& v : slopesOn(solids, "w1", WallSide::Left)) CHECK(v.y == Approx(-0.05 / height).margin(1e-9));
}

TEST_CASE("a batter that would leave less than 0.05 m at the top is cut back and reported", "[slope]") {
    Floor f = squareWith(0.0, 0.1);
    const WallSlope slope = wallSlope(f.walls[0]);
    CHECK(slope.clamped);
    CHECK(slope.batter == Approx((0.2 - kMinWallTopThickness) / 2.0));
    const std::vector<BuildProblem> problems = slopedWallProblems(f);
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].code == "wall_top_too_thin");
    CHECK(problems[0].object == "w1");
    CHECK(problems[0].severity == BuildSeverity::Warning);

    f.walls[0].batter = 0.05;
    CHECK_FALSE(wallSlope(f.walls[0]).clamped);
    CHECK(slopedWallProblems(f).empty());
    f.walls[0].batter = -0.5;
    CHECK(wallSlope(f.walls[0]).batter == Approx(-0.5));
    CHECK(thicknessAt(f, f.walls[0], wallHeight(f, f.walls[0])) == Approx(0.2 + 1.0));
}

TEST_CASE("a leaning wall's corner with an upright wall is the meeting of the two sloped planes", "[slope]") {
    const Floor f = squareWith(30.0, 0.0);
    const std::vector<WallSolid> solids = wallSolids(f);
    const double tilt = std::tan(degrees(30.0));
    // The corner of the room's w1 face and w2 face: the leaning face moves, the upright one does not, so the corner
    // slides along the upright face by the lean.
    for (const WallRing* ring : ringsOf(solids)) {
        for (std::size_t i = 0; i < ring->points.size() && ring->slope.size() == ring->points.size(); ++i) {
            const Vec2 p = ring->points[i];
            if (std::fabs(p.x - 3.9) < 1e-6 && std::fabs(p.y + 0.1) < 1e-6) {
                CHECK(ring->slope[i].x == Approx(0.0).margin(1e-9));
                CHECK(ring->slope[i].y == Approx(-tilt).margin(1e-9));
            }
        }
    }
}

TEST_CASE("an opening in a leaning wall is cut and filled along the lean", "[slope]") {
    Floor f = squareWith(15.0, 0.0);
    Opening window = doorOn("w1", 2.0);
    window.id = "o1";
    window.type = OpeningType::Window;
    window.sill = 0.9;
    window.height = 1.2;
    window.width = 1.2;
    f.openings.push_back(window);
    const OpeningBuildResult built = openingBuild(f, window, 0.0);
    REQUIRE(built.status.ok());
    const double tilt = std::tan(degrees(15.0));
    CHECK(built.opening.shear == Approx(tilt));
    REQUIRE(built.opening.cutter.right.size() == built.opening.cutter.left.size());
    const double reach = 0.1 + kBuildCutMargin;
    for (std::size_t i = 0; i < built.opening.cutter.right.size(); ++i) {
        const Vec3& r = built.opening.cutter.right[i];
        const Vec3& l = built.opening.cutter.left[i];
        // The right side of w1 is world -y.
        CHECK(r.y == Approx(-(reach + tilt * r.z)).margin(1e-9));
        CHECK(l.y == Approx(reach - tilt * l.z).margin(1e-9));
    }
}

TEST_CASE("an opening in an upright wall has no shear and its cutter is as before", "[slope]") {
    Floor f = squareWith(0.0, 0.0);
    const Opening door = doorOn("w1", 2.0);
    const OpeningBuildResult built = openingBuild(f, door, 0.0);
    REQUIRE(built.status.ok());
    CHECK(built.opening.shear == 0.0);
    CHECK(built.opening.thickness == Approx(0.2));
    for (const Vec3& p : built.opening.cutter.right) CHECK(p.y == Approx(-(0.1 + kBuildCutMargin)));
}

TEST_CASE("an opening in a battered wall takes the thickness half way up it", "[slope]") {
    Floor f = squareWith(0.0, 0.05);
    Opening window = doorOn("w1", 2.0);
    window.type = OpeningType::Window;
    window.sill = 1.0;
    window.height = 1.0;
    const OpeningBuildResult built = openingBuild(f, window, 0.0);
    REQUIRE(built.status.ok());
    const double top = wallHeight(f, f.walls[0]);
    CHECK(built.opening.thickness == Approx(0.2 - 2.0 * 0.05 * 1.5 / top));
}

TEST_CASE("an opening in a battered wall of a raised room measures its thickness from the storey level", "[slope]") {
    Floor f = squareWith(0.0, 0.05);
    f.rooms[0].levelOffset = 0.4;
    Opening window = doorOn("w1", 2.0);
    window.type = OpeningType::Window;
    window.sill = 1.0;
    window.height = 1.0;
    const OpeningBuildResult built = openingBuild(f, window, 0.0);
    REQUIRE(built.status.ok());
    const double top = wallHeight(f, f.walls[0]);
    CHECK(built.opening.sill == Approx(1.4));
    CHECK(built.opening.thickness == Approx(0.2 - 2.0 * 0.05 * 1.9 / top));
}

TEST_CASE("the ceiling of a room follows the tops of a leaning wall", "[slope]") {
    Floor f = squareWith(-10.0, 0.0);
    const std::vector<WallSolid> solids = wallSolids(f);
    std::optional<RoomBuild> room = roomBuild(f, f.rooms[0], 0.0);
    REQUIRE(room);
    const std::vector<WorldPolygon> before = room->ceilingPolygons;
    followWallTops(*room, solids, f.ceilingHeight);
    REQUIRE(room->ceilingPolygons.size() == before.size());
    const double shift = std::tan(degrees(10.0)) * f.ceilingHeight;
    int moved = 0;
    for (std::size_t i = 0; i < before[0].outline.size(); ++i) {
        const Vec2 a = before[0].outline[i];
        const Vec2 b = room->ceilingPolygons[0].outline[i];
        CHECK(b.x == Approx(a.x).margin(1e-9));
        if (std::fabs(b.y - a.y) > 1e-9) {
            ++moved;
            CHECK(b.y - a.y == Approx(shift).margin(1e-6));
            CHECK(a.y > -1.0);
        }
    }
    CHECK(moved == 2);
}

TEST_CASE("the footprint reaches the top of an outward leaning wall and ignores an inward one", "[slope]") {
    const auto lowestPlanY = [](const Floor& f) {
        double lowest = 1e300;
        for (const PlanArea& a : floorFootprint(f)) {
            for (const Vec2& p : a.outline) lowest = std::min(lowest, p.y);
        }
        return lowest;
    };
    const Floor upright = squareWith(0.0, 0.0);
    CHECK(lowestPlanY(upright) == Approx(-0.1).margin(1e-6));
    const Floor out = squareWith(-10.0, 0.0);
    CHECK(lowestPlanY(out) == Approx(-0.1 - std::tan(degrees(10.0)) * out.ceilingHeight).margin(1e-4));
    const Floor in = squareWith(10.0, 0.0);
    CHECK(lowestPlanY(in) == Approx(-0.1).margin(1e-6));
}

TEST_CASE("the collision of a leaning wall is made of hulls that lean with it", "[slope]") {
    const Project project = [] {
        Project p = squareProjectWithWalls();
        p.plan.floors[0] = squareWith(20.0, 0.0);
        return p;
    }();
    const BuildPlan plan = makeBuildPlan(project, BuildAssetSource{}, sampleMaterialSource());
    REQUIRE_FALSE(plan.floors.empty());
    const Floor& floor = project.plan.floors[0];
    const std::vector<CollisionShape> shapes = floorCollision(floor, plan.floors[0]);
    REQUIRE_FALSE(shapes.empty());
    CHECK(shapes[0].kind == CollisionTargetKind::Walls);
    CHECK_FALSE(shapes[0].hulls.empty());
    const double tilt = std::tan(degrees(20.0));
    double lowest = 1e300;
    for (const std::vector<Vec3>& hull : shapes[0].hulls) {
        for (const Vec3& p : hull) {
            if (p.z > plan.floors[0].elevation + 1.0) lowest = std::min(lowest, p.y);
        }
    }
    CHECK(lowest < -0.1 - tilt);
}

TEST_CASE("a leaning wall is one unique sloped piece of the kit", "[slope][kit]") {
    Project project = squareProjectWithWalls();
    project.plan.floors[0] = squareWith(10.0, 0.0);
    clearMaterialDefaults(project);
    const BuildPlan plan = makeBuildPlan(project, BuildAssetSource{}, sampleMaterialSource());
    const ModularKit kit = modularKit(project, plan);
    int sloped = 0;
    for (const KitPiece& piece : kit.pieces) {
        if (piece.kind != KitPieceKind::Sloped) continue;
        ++sloped;
        CHECK(piece.id.rfind("Sloped_", 0) == 0);
        bool hasSlope = false;
        for (const KitSolid& s : piece.solids) hasSlope = hasSlope || !s.outline.slope.empty();
        CHECK(hasSlope);
    }
    CHECK(sloped == 1);
    CHECK(kitPieceKindName(KitPieceKind::Sloped) == "sloped");
    CHECK(kitPieceKindFromName("sloped") == KitPieceKind::Sloped);

    Project upright = squareProjectWithWalls();
    upright.plan.floors[0] = squareWith(0.0, 0.0);
    for (const KitPiece& piece : modularKit(upright, makeBuildPlan(upright, BuildAssetSource{}, sampleMaterialSource())).pieces) {
        CHECK(piece.kind != KitPieceKind::Sloped);
    }
}

TEST_CASE("the build job carries slopes and shears only for sloped walls", "[slope]") {
    Project project = squareProjectWithWalls();
    project.plan.floors[0] = squareWith(10.0, 0.0);
    project.plan.floors[0].openings.push_back([] {
        Opening o = doorOn("w1", 2.0);
        o.id = "o1";
        return o;
    }());
    const BuildPlan plan = makeBuildPlan(project, BuildAssetSource{}, sampleMaterialSource());
    REQUIRE_FALSE(plan.floors.empty());
    CHECK(plan.floors[0].openings[0].shear == Approx(std::tan(degrees(10.0))));
    bool any = false;
    for (const WallRing* ring : ringsOf(plan.floors[0].wallSolids)) any = any || !ring->slope.empty();
    CHECK(any);
}

TEST_CASE("an asset set too far across a battered wall is reported", "[slope]") {
    Floor f = squareWith(0.0, 0.05);
    Opening window = doorOn("w1", 2.0);
    window.id = "o1";
    window.type = OpeningType::Window;
    window.sill = 1.0;
    window.height = 1.0;
    window.depth = 0.2;
    f.openings.push_back(window);
    const std::vector<BuildProblem> problems = slopedWallProblems(f);
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].code == "opening_outside_sloped_wall");
    CHECK(problems[0].object == "o1");

    f.openings[0].depth = 0.0;
    CHECK(slopedWallProblems(f).empty());
}

TEST_CASE("a band follows a leaning wall's face", "[slope][band]") {
    const Floor f = squareWith(10.0, 0.0);
    FloorBuild build;
    build.elevation = 0.0;
    build.wallSolids = wallSolids(f);
    FacadeBand band;
    band.height = 1.0;
    band.walls = {"w1"};
    const BandBuild made = bandBuild(f, build, band);
    REQUIRE_FALSE(made.sweeps.empty());
    // The outside face of w1 is at world y = 0.1 and leans 1 m x tan(10 degrees) toward the room by the band's foot.
    const double face = 0.1 - std::tan(degrees(10.0)) * 1.0;
    double outermost = -1e300;
    for (const Sweep& s : made.sweeps) {
        for (const auto& section : s.sections) {
            for (const Vec3& p : section) {
                if (std::fabs(p.z - 1.0) < 1e-6 && p.x > 1.0 && p.x < 3.0) outermost = std::max(outermost, p.y);
            }
        }
    }
    CHECK(outermost == Approx(face + band.profileDepth).margin(1e-6));
}

TEST_CASE("a frame on a leaning wall is left out and reported", "[slope][frame]") {
    Plan plan;
    plan.floors = {squareWith(10.0, 0.0)};
    FacadeFrame frame;
    frame.id = "fr1";
    frame.wall = "w1";
    frame.start = 1.0;
    frame.end = 2.0;
    frame.fromFloor = "f1";
    frame.toFloor = "f1";
    const FrameBuild made = frameBuild(plan, {}, {0.0}, frame);
    CHECK(made.code == "frame_on_sloped_wall");
    CHECK(made.prisms.empty());

    plan.floors = {squareWith(0.0, 0.0)};
    CHECK(frameBuild(plan, {}, {0.0}, frame).prisms.size() > 0);
}

TEST_CASE("cladding follows a leaning wall's face", "[slope][cladding]") {
    const Floor f = squareWith(10.0, 0.0);
    CladdingZone zone;
    zone.id = "c1";
    zone.side = WallSide::Left;
    zone.start = 0.5;
    zone.end = 3.5;
    zone.bottom = 0.0;
    zone.top = 2.0;
    zone.material = "plaster";
    const CladdingFaces made = claddingFaces(f, f.walls[0], zone, 0.0);
    REQUIRE_FALSE(made.faces.empty());
    double low = 1e300;
    double high = -1e300;
    for (const PartFace& face : made.faces) {
        for (const Vec3& p : face.outline) {
            if (std::fabs(p.z) < 1e-9) low = std::min(low, p.y);
            if (std::fabs(p.z - 2.0) < 1e-9) high = std::min(high, p.y);
        }
    }
    CHECK(low - high == Approx(std::tan(degrees(10.0)) * 2.0).margin(1e-6));
}

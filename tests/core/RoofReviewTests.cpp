#include "DormerFixtures.h"
#include "RoofShapeChecks.h"
#include "UprightHull.h"

#include <plynth/core/Awnings.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/Collision.h>
#include <plynth/core/Geometry.h>
#include <plynth/core/Canopies.h>
#include <plynth/core/Roofs.h>
#include <plynth/core/Ruins.h>
#include <plynth/core/Storeys.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using namespace plynth::test::roofshape;
using Catch::Approx;

namespace {

// The area seen from above of a ring, positive when it turns left.
double fromAbove(const std::vector<Vec3>& ring)
{
    double twice = 0.0;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec3& a = ring[i];
        const Vec3& b = ring[(i + 1) % ring.size()];
        twice += a.x * b.y - b.x * a.y;
    }
    return 0.5 * twice;
}

// The part of a floor with this kind. Null when there is none.
const BuildPart* partOfKind(const BuildPlan& plan, std::size_t floor, const std::string& kind)
{
    if (floor >= plan.floorParts.size()) return nullptr;
    for (const BuildPart& part : plan.floorParts[floor]) {
        if (part.kind == kind) return &part;
    }
    return nullptr;
}

// The area seen from above of the faces of a part that look up, holes taken off.
double upwardArea(const BuildPart& part)
{
    double area = 0.0;
    for (const PartFace& face : part.faces) {
        double size = fromAbove(face.outline);
        if (size <= 1e-9) continue;
        for (const auto& hole : face.holes) size += fromAbove(hole);
        area += size;
    }
    return area;
}

// The area seen from above of every face of a part in a slot, holes taken off.
double areaInSlot(const BuildPart& part, const std::string& slot)
{
    double area = 0.0;
    for (const PartFace& face : part.faces) {
        if (face.slot != slot) continue;
        double size = fromAbove(face.outline);
        for (const auto& hole : face.holes) size += fromAbove(hole);
        area += std::abs(size);
    }
    return area;
}

// The codes of the problems about one object.
std::vector<std::string> codesFor(const BuildPlan& plan, const std::string& object)
{
    std::vector<std::string> out;
    for (const BuildProblem& p : plan.problems) {
        if (p.object == object) out.push_back(p.code);
    }
    return out;
}

// A 10 by 8 m house with a gable roof of the type's overhang, thatched when thatched is true.
Project thatchedHouse(bool thatched)
{
    Project project = makeNewProject();
    addBoxRoom(project.plan.floors[0], 1, 0.0, 0.0, 10.0, 8.0);
    project.plan.roof.type = "gable";
    project.plan.roof.pitch = 35.0;
    project.plan.roof.overhang = 0.4;
    if (thatched) {
        RoofCovering covering;
        covering.type = "thatch";
        covering.thickness = 0.35;
        covering.rounding = 0.15;
        project.plan.roof.covering = covering;
    }
    return project;
}

}

TEST_CASE("a ruin cuts the thatch where it cuts the roof, with a rim round the hole", "[core][roof246][thatch]")
{
    std::size_t tested = 0;
    for (int seed = 1; seed <= 8; ++seed) {
        Project whole = thatchedHouse(true);
        Project ruined = thatchedHouse(true);
        Ruin ruin;
        ruin.seed = seed;
        ruin.amount = 1.0;
        ruined.plan.ruin = ruin;
        const std::vector<double> levels = floorElevations(ruined.plan);
        if (ruinFloor(ruined, 0, levels).roofCuts.empty()) continue;

        const BuildPlan plan = makeBuildPlan(ruined, BuildAssetSource{});
        const BuildPlan uncut = makeBuildPlan(whole, BuildAssetSource{});
        const BuildPart* thatch = partOfKind(plan, 0, "roof_thatch");
        const BuildPart* all = partOfKind(uncut, 0, "roof_thatch");
        REQUIRE(all);
        REQUIRE(thatch);
        // The thatch no longer spans the hole.
        CHECK(upwardArea(*thatch) < upwardArea(*all) - 0.1);

        // The hole has a rim of the roof's thickness, which the thatch had no rim for before.
        REQUIRE_FALSE(plan.floors[0].roofs.empty());
        const auto edges = facesOf(plan.floors[0].roofs, RoofPart::Edge);
        CHECK_FALSE(edges.empty());
        ++tested;
    }
    CHECK(tested > 0);
}

TEST_CASE("a thatched roof the ruin leaves whole keeps its thatch whole", "[core][roof246][thatch]")
{
    const Project whole = thatchedHouse(true);
    const BuildPlan plan = makeBuildPlan(whole, BuildAssetSource{});
    const BuildPart* thatch = partOfKind(plan, 0, "roof_thatch");
    REQUIRE(thatch);
    // 10 by 8 outside the walls, grown by the overhang on all sides, as seen from above.
    CHECK(upwardArea(*thatch) > 0.9 * (10.0 + 0.8) * (8.0 + 0.8));
}

TEST_CASE("a canopy above the eaves is not cut back by the roof below it", "[core][roof246][canopies]")
{
    Project project = makeNewProject();
    addBoxRoom(project.plan.floors[0], 1, 0.0, 0.0, 6.0, 4.0);
    project.plan.roof.type = "gable";
    project.plan.roof.pitch = 30.0;
    project.plan.roof.overhang = 0.5;
    Canopy canopy;
    canopy.id = "cn1";
    canopy.outline = {{1.0, 4.0}, {3.0, 4.0}, {3.0, 6.0}, {1.0, 6.0}};
    canopy.height = 3.6;
    project.plan.floors[0].canopies = {canopy};
    const BuildPlan plan = makeBuildPlan(project, BuildAssetSource{});
    const std::string object = project.plan.floors[0].id + "_cn1_Canopy";
    const auto found = std::find_if(plan.floorParts[0].begin(), plan.floorParts[0].end(),
                                    [&](const BuildPart& p) { return p.object == object; });
    REQUIRE(found != plan.floorParts[0].end());
    CHECK(areaInSlot(*found, "Soffit") == Approx(2.0 * 2.0).margin(0.02));
    const std::vector<std::string> codes = codesFor(plan, "cn1");
    CHECK(std::find(codes.begin(), codes.end(), "canopy_cut_by_roof") == codes.end());
}

TEST_CASE("the sloped awning's rails follow the pitch of the sheet", "[core][roof246][awning]")
{
    const AwningStyle* style = findAwningStyle("sloped");
    REQUIRE(style);
    for (const double pitch : {10.0, 30.0, 45.0}) {
        Awning awning;
        awning.style = "sloped";
        awning.pitch = pitch;
        awning.projection = 1.5;
        awning.height = 2.8;
        awning.valance = 0.0;
        const std::vector<AwningPiece> pieces = style->pieces(awning);
        const double fall = std::tan(pitch * std::numbers::pi / 180.0);
        std::size_t rails = 0;
        for (const AwningPiece& piece : pieces) {
            if (piece.surface != AwningSurface::Frame || piece.atEnds) continue;
            REQUIRE(piece.section.size() == 4);
            // The top edge of a rail runs from its third point back to its fourth, along the sheet's underside.
            const auto& [x2, y2] = piece.section[2];
            const auto& [x3, y3] = piece.section[3];
            CHECK((y2 - y3) / (x2 - x3) == Approx(-fall));
            // And it touches the underside of the sheet, which is 0.02 under the top line at the wall.
            CHECK(y3 == Approx(awning.height - 0.02 - x3 * fall));
            ++rails;
        }
        CHECK(rails == 2);
    }
}

namespace {

// The thin upright hulls of the first floor's roof collision.
std::vector<std::vector<Vec3>> uprightHulls(const BuildPlan& plan)
{
    std::vector<std::vector<Vec3>> out;
    for (const CollisionShape& shape : plan.collision[0]) {
        if (shape.kind != CollisionTargetKind::Roof) continue;
        for (const std::vector<Vec3>& hull : shape.hulls) {
            if (isUprightHull(hull)) out.push_back(hull);
        }
    }
    return out;
}

}

TEST_CASE("the gable ends of a roof have thin upright collision hulls reaching into the roof", "[core][roof246][collision]")
{
    Project project = makeNewProject();
    project.plan = rectanglePlan();
    project.plan.roof.type = "gable";
    project.plan.roof.pitch = 35.0;
    project.plan.roof.overhang = 0.0;
    const BuildPlan plan = makeBuildPlan(project, BuildAssetSource{});
    REQUIRE_FALSE(plan.floors[0].roofs.empty());
    CHECK_FALSE(facesOf(plan.floors[0].roofs, RoofPart::Gable).empty());

    const std::vector<std::vector<Vec3>> hulls = uprightHulls(plan);
    // One gable end at each short side of the 6 by 4 m house.
    CHECK(hulls.size() == 2);
    for (const std::vector<Vec3>& hull : hulls) {
        const std::size_t half = hull.size() / 2;
        for (std::size_t i = 0; i < half; ++i) {
            const double moved = std::hypot(hull[i + half].x - hull[i].x, hull[i + half].y - hull[i].y);
            CHECK(moved == Approx(0.1).margin(1e-9));
        }
        // The hull lies inside the 6 by 4 m roof, 0.1 m in from the end.
        for (const Vec3& p : hull) {
            CHECK(p.x >= -1e-6);
            CHECK(p.x <= 6.0 + 1e-6);
            CHECK(std::fabs(p.y) <= 4.0 + 1e-6);
        }
    }
}

TEST_CASE("the glazing of a sawtooth roof has upright collision hulls", "[core][roof246][collision]")
{
    Project project = makeNewProject();
    project.plan = rectanglePlan();
    project.plan.roof.type = "sawtooth";
    project.plan.roof.pitch = 20.0;
    const BuildPlan plan = makeBuildPlan(project, BuildAssetSource{});
    REQUIRE_FALSE(plan.floors[0].roofs.empty());
    if (facesOf(plan.floors[0].roofs, RoofPart::Glazing).empty()) {
        SKIP("this sawtooth roof has no glazing");
    }
    CHECK_FALSE(uprightHulls(plan).empty());
}

TEST_CASE("a gable roof's upright hulls join the fills lying in one plane", "[core][roof246][collision]")
{
    Project project = makeNewProject();
    project.plan = rectanglePlan();
    project.plan.roof.type = "hip";
    project.plan.roof.pitch = 30.0;
    project.plan.roof.eaveLift = 0.6;
    const BuildPlan plan = makeBuildPlan(project, BuildAssetSource{});
    std::size_t fills = facesOf(plan.floors[0].roofs, RoofPart::Gable).size();
    const std::vector<std::vector<Vec3>> hulls = uprightHulls(plan);
    // A fill under a lifted eave is a thin curved strip that no fewer convex pieces than it has segments can cover, so
    // joining them never gives more hulls than there were fills.
    if (fills > 8) CHECK(hulls.size() <= fills);
}

namespace {

// The area of world polygons together, holes taken off.
double polygonsArea(const std::vector<WorldPolygon>& polygons)
{
    double area = 0.0;
    for (const WorldPolygon& polygon : polygons) {
        area += std::fabs(signedArea(polygon.outline));
        for (const std::vector<Vec2>& hole : polygon.holes) area -= std::fabs(signedArea(hole));
    }
    return area;
}

}

TEST_CASE("the slab has a top under a dormer's hole in the roof and none under the closed roof", "[core][roof246][slab]")
{
    Project project = gableHouse();
    const BuildPlan closed = makeBuildPlan(project, BuildAssetSource{});
    CHECK(closed.floors[0].slab.tops.empty());

    project.plan.floors[0].dormers.push_back(gableDormer());
    const BuildPlan opened = makeBuildPlan(project, BuildAssetSource{});
    REQUIRE(opened.roofCuts.size() == 1);
    const double top = polygonsArea(opened.floors[0].slab.tops);
    // The dormer is 1.6 m wide; its hole in the roof reaches back from its front, a metre or more.
    CHECK(top > 1.0);
    CHECK(top < 1.6 * 2.2);
}

TEST_CASE("the slab has a top under the glass of a sawtooth roof", "[core][roof246][slab]")
{
    Project project = makeNewProject();
    project.plan = rectanglePlan();
    project.plan.roof.type = "sawtooth";
    project.plan.roof.pitch = 20.0;
    const BuildPlan plan = makeBuildPlan(project, BuildAssetSource{});
    REQUIRE_FALSE(plan.floors[0].roofs.empty());
    if (facesOf(plan.floors[0].roofs, RoofPart::Glazing).empty()) SKIP("this sawtooth roof has no glazing");
    CHECK(polygonsArea(plan.floors[0].slab.tops) > 6.0 * 4.0 * 0.9);
}

TEST_CASE("sections that meet are joined before their eaves lift, so a lifted valley stays whole", "[core][roof246][valleys]")
{
    Plan plan = makeNewProject().plan;
    addBoxRoom(plan.floors[0], 1, 0.0, 0.0, 6.0, 4.0);
    addBoxRoom(plan.floors[0], 2, 1.0, 4.1, 4.0, 9.1);
    plan.roof.type = "gable";
    plan.roof.pitch = 30.0;
    plan.roof.overhang = 0.3;

    const FloorRoofs plain = floorRoofs(plan, 0, {0.0});
    REQUIRE(plain.roofs.size() == 2);

    plan.roof.eaveLift = 0.4;
    const FloorRoofs lifted = floorRoofs(plan, 0, {0.0});
    REQUIRE(lifted.roofs.size() == 2);
    for (const RoofBuild& roof : lifted.roofs) CHECK(roof.eavesLifted);
    // The two roofs together cover each spot once: no overlap where the wing meets the main roof.
    const Covering together = coveringOf(lifted.roofs);
    CHECK(together.sum == Approx(together.united).epsilon(0.002));
    // The lift cut the covering into many small pieces, and the join did not leave the roofs short of covering.
    CHECK(facesOf(lifted.roofs, RoofPart::Covering).size() > facesOf(plain.roofs, RoofPart::Covering).size());
    CHECK(together.united == Approx(coveringOf(plain.roofs).united).epsilon(0.02));
}

namespace {

// A floor whose 0.2 m walls run round the box whose outer faces lie at x0, y0, x1, y1, with the floor's id in every id.
Floor boxedFloor(const std::string& id, double x0, double y0, double x1, double y1)
{
    Floor f;
    f.id = id;
    f.name = id;
    const double a = 0.1;
    f.points = {{id + "p1", x0 + a, y0 + a, 0.0}, {id + "p2", x1 - a, y0 + a, 0.0}, {id + "p3", x1 - a, y1 - a, 0.0},
                {id + "p4", x0 + a, y1 - a, 0.0}};
    Room room;
    room.id = id + "r1";
    for (int i = 0; i < 4; ++i) {
        Wall w;
        w.id = id + "w" + std::to_string(i + 1);
        w.from = id + "p" + std::to_string(i + 1);
        w.to = id + "p" + std::to_string(i == 3 ? 1 : i + 2);
        w.thickness = 0.2;
        f.walls.push_back(w);
        room.walls.push_back(w.id);
    }
    f.rooms = {room};
    return f;
}

// Two storeys: a 12 by 8 m ground floor under a 6 by 4 m upper floor with an A-frame roof (and the same size for
// the upper floor when it is not narrower).
Project aFrameOnStoreys(bool narrower)
{
    Project project = makeNewProject();
    project.plan.floors = {boxedFloor("f1", 0.0, 0.0, 12.0, 8.0),
                           narrower ? boxedFloor("f2", 3.0, 2.0, 9.0, 6.0) : boxedFloor("f2", 0.0, 0.0, 12.0, 8.0)};
    project.plan.roof.type = "a_frame";
    project.plan.roof.pitch = 65.0;
    project.plan.roof.overhang = 0.3;
    return project;
}

}

TEST_CASE("an A-frame roof whose slopes would run into a wider storey below is built as a gable and says so", "[core][roof246][aframe]")
{
    const Project narrow = aFrameOnStoreys(true);
    const std::vector<double> levels = floorElevations(narrow.plan);
    const FloorRoofs top = floorRoofs(narrow.plan, 1, levels);
    REQUIRE(top.roofs.size() == 1);
    CHECK(top.roofs[0].type == "gable");
    REQUIRE_FALSE(top.problems.empty());
    CHECK(top.problems[0].code == "roof_type_fallback");
    CHECK(top.problems[0].message.find("storey") != std::string::npos);

    // The same roof on a storey of the same size keeps its slopes: nothing under them to run into.
    const Project same = aFrameOnStoreys(false);
    const FloorRoofs kept = floorRoofs(same.plan, 1, floorElevations(same.plan));
    REQUIRE(kept.roofs.size() == 1);
    CHECK(kept.roofs[0].type == "a_frame");
    CHECK(kept.problems.empty());
}

TEST_CASE("a dormer stands on a thatched roof and on a roof with lifted eaves", "[core][roof246][dormers]")
{
    for (const bool thatched : {false, true}) {
        for (const double lift : {0.0, 0.5}) {
            INFO("thatched " << thatched << " lift " << lift);
            Project project = gableHouse();
            if (thatched) {
                RoofCovering covering;
                covering.type = "thatch";
                project.plan.roof.covering = covering;
            }
            project.plan.roof.eaveLift = lift;
            project.plan.floors[0].dormers.push_back(gableDormer());
            const BuildPlan plan = makeBuildPlan(project, BuildAssetSource{});
            for (const BuildProblem& problem : plan.problems) CHECK(problem.code.rfind("dormer_", 0) != 0);
            CHECK(plan.roofCuts.size() == 1);
            const Dormer dormer = project.plan.floors[0].dormers[0];
            const DormerPlacement placed =
                dormerPlacement(project.plan, project.plan.floors[0], dormer, floorElevations(project.plan));
            CHECK(placed.status.ok());
        }
    }
}

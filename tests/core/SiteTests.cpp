#include "BuildFixtures.h"
#include "NativeSceneSupport.h"
#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/Collision.h>
#include <plynth/core/Decks.h>
#include <plynth/core/ExportGroups.h>
#include <plynth/core/Site.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using Catch::Approx;

namespace {

// A rectangle on the plan.
std::vector<PlanXY> rectangle(double x0, double y0, double x1, double y1)
{
    return {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
}

// A fence along these plan points, the other values at their defaults.
SiteBoundary fenceOf(const std::string& id, std::vector<PlanXY> points, bool closed = false)
{
    SiteBoundary fence;
    fence.id = id;
    fence.points = std::move(points);
    fence.closed = closed;
    return fence;
}

// A gate at this offset and width.
Gate gateOf(const std::string& id, double offset, double width = 1.0)
{
    Gate gate;
    gate.id = id;
    gate.offset = offset;
    gate.width = width;
    return gate;
}

// A site surface of this kind and outline.
SiteSurface surfaceOf(const std::string& id, std::vector<PlanXY> outline, SiteSurfaceKind kind = SiteSurfaceKind::Path,
                      double thickness = 0.05)
{
    SiteSurface surface;
    surface.id = id;
    surface.kind = kind;
    surface.outline = std::move(outline);
    surface.thickness = thickness;
    return surface;
}

// The part maker with this id.
const PartMaker* maker(std::string_view id)
{
    for (const PartMaker* m : allPartMakers()) {
        if (m->id() == id) return m;
    }
    return nullptr;
}

// What the site maker gives for a project.
PartOutput siteParts(const Project& project)
{
    const PartMaker* site = maker("site");
    REQUIRE(site != nullptr);
    const std::vector<double> levels = floorElevations(project.plan);
    const std::vector<FloorBuild> floors;
    PartInput input;
    input.project = &project;
    input.levels = &levels;
    input.floors = &floors;
    return site->siteParts(input);
}

// What the foundation maker gives for one floor of a project.
PartOutput foundationParts(const Project& project, std::size_t floorIndex = 0)
{
    const PartMaker* foundation = maker("foundation");
    REQUIRE(foundation != nullptr);
    const std::vector<double> levels = floorElevations(project.plan);
    const std::vector<FloorBuild> floors;
    PartInput input;
    input.project = &project;
    input.floor = &project.plan.floors[floorIndex];
    input.floorIndex = floorIndex;
    input.levels = &levels;
    input.floors = &floors;
    return foundation->floorParts(input);
}

// The part with this object name, or null.
const BuildPart* partNamed(const PartOutput& out, const std::string& object)
{
    for (const BuildPart& part : out.parts) {
        if (part.object == object) return &part;
    }
    return nullptr;
}

// A part looked up in output that is about to go away would point at nothing, so that is refused.
const BuildPart* partNamed(const PartOutput&& out, const std::string& object) = delete;

// The problems with this code.
std::vector<BuildProblem> withCode(const std::vector<BuildProblem>& problems, const std::string& code)
{
    std::vector<BuildProblem> out;
    for (const BuildProblem& p : problems) {
        if (p.code == code) out.push_back(p);
    }
    return out;
}

// The area of a polygon with holes, the holes taken off.
double polygonArea(const std::vector<Vec2>& outline, const std::vector<std::vector<Vec2>>& holes)
{
    double area = signedArea(outline);
    for (const auto& hole : holes) area += signedArea(hole);
    return area;
}

// A ring of a face seen from above.
std::vector<Vec2> flat(const std::vector<Vec3>& ring)
{
    std::vector<Vec2> out;
    for (const Vec3& p : ring) out.push_back({p.x, p.y});
    return out;
}

// The area of every face of a part seen from above, the holes taken off.
double faceArea(const BuildPart& part)
{
    double area = 0.0;
    for (const PartFace& face : part.faces) {
        std::vector<std::vector<Vec2>> holes;
        for (const auto& hole : face.holes) holes.push_back(flat(hole));
        area += polygonArea(flat(face.outline), holes);
    }
    return area;
}

// The area of every prism of a part seen from above, the holes taken off.
double prismArea(const BuildPart& part)
{
    double area = 0.0;
    for (const PartPrism& prism : part.prisms) area += polygonArea(prism.outline, prism.holes);
    return area;
}

// Says whether a ring has no edge that crosses another.
bool simpleRing(const std::vector<Vec2>& ring)
{
    const std::size_t n = ring.size();
    const auto cross = [](Vec2 p, Vec2 q, Vec2 r) { return (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x); };
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = i + 2; j < n; ++j) {
            if (i == 0 && j == n - 1) continue;
            const Vec2 a = ring[i], b = ring[(i + 1) % n], c = ring[j], d = ring[(j + 1) % n];
            const double d1 = cross(a, b, c), d2 = cross(a, b, d), d3 = cross(c, d, a), d4 = cross(c, d, b);
            if (((d1 > 1e-12 && d2 < -1e-12) || (d1 < -1e-12 && d2 > 1e-12)) &&
                ((d3 > 1e-12 && d4 < -1e-12) || (d3 < -1e-12 && d4 > 1e-12))) {
                return false;
            }
        }
    }
    return true;
}

// Checks that every prism of a part is a closed solid: an outline turning left with holes turning right, none
// crossing itself, and a top above its bottom; that every face is flat and turns left; and that every collision
// piece is convex with height.
void requireClosedAndPlanar(const BuildPart& part)
{
    for (const PartPrism& prism : part.prisms) {
        REQUIRE(prism.outline.size() >= 3);
        CHECK(signedArea(prism.outline) > 0.0);
        CHECK(simpleRing(prism.outline));
        for (const auto& hole : prism.holes) {
            CHECK(signedArea(hole) < 0.0);
            CHECK(simpleRing(hole));
        }
        CHECK(prism.top > prism.bottom);
        CHECK_FALSE(prism.slot.empty());
    }
    for (const PartFace& face : part.faces) {
        REQUIRE(face.outline.size() >= 3);
        const double z = face.outline.front().z;
        for (const Vec3& p : face.outline) CHECK(p.z == Approx(z));
        for (const auto& hole : face.holes) {
            for (const Vec3& p : hole) CHECK(p.z == Approx(z));
            CHECK(signedArea(flat(hole)) < 0.0);
        }
        CHECK(signedArea(flat(face.outline)) > 0.0);
        CHECK(simpleRing(flat(face.outline)));
    }
    for (const CollisionPiece& piece : part.collision) {
        CHECK(isConvexRing(piece.outline));
        CHECK(piece.top > piece.bottom);
    }
}

// The square build project with the ground on, margin metres round everything.
Project groundProject(double margin = 2.0)
{
    Project project = buildProject();
    project.plan.site.ground.enabled = true;
    project.plan.site.ground.margin = margin;
    return project;
}

// The smallest and largest world X of every prism point of a part.
std::pair<double, double> xRange(const BuildPart& part)
{
    double low = std::numeric_limits<double>::max();
    double high = -low;
    for (const PartPrism& prism : part.prisms) {
        for (const Vec2& p : prism.outline) {
            low = std::min(low, p.x);
            high = std::max(high, p.x);
        }
    }
    for (const PartSweep& sweep : part.sweeps) {
        for (const auto& section : sweep.sweep.sections) {
            for (const Vec3& p : section) {
                low = std::min(low, p.x);
                high = std::max(high, p.x);
            }
        }
    }
    return {low, high};
}

}

TEST_CASE("checkSiteBoundary takes good fences and walls and refuses the rest", "[site]")
{
    CHECK(checkSiteBoundary(fenceOf("", {{0.0, 0.0}, {5.0, 0.0}, {5.0, 5.0}})).ok());
    CHECK(checkSiteBoundary(fenceOf("", rectangle(0.0, 0.0, 5.0, 5.0), true)).ok());
    SiteBoundary wall = fenceOf("", {{0.0, 0.0}, {5.0, 0.0}});
    wall.kind = BoundaryKind::Wall;
    wall.height = 3.5;
    wall.style = "not_a_style";
    CHECK(checkSiteBoundary(wall).ok());

    const auto refused = [](const SiteBoundary& boundary, const std::string& message) {
        const Status s = checkSiteBoundary(boundary);
        CHECK(s.code == ErrorCode::InvalidValue);
        CHECK(s.message == message);
    };
    refused(fenceOf("", {{0.0, 0.0}}), "A fence line needs at least two points.");
    refused(fenceOf("", {{0.0, 0.0}, {5.0, 0.0}}, true), "A closed fence line needs at least three points.");
    refused(fenceOf("", {{0.0, 0.0}, {std::numeric_limits<double>::infinity(), 0.0}}),
            "The fence line points must be finite numbers.");
    refused(fenceOf("", {{0.0, 0.0}, {5.0, 0.0}, {5.05, 0.0}}), "Each piece of a fence line must be at least 0.1 m long.");
    refused(fenceOf("", {{0.0, 0.0}, {0.0, 0.0}}), "Each piece of a fence line must be at least 0.1 m long.");
    refused(fenceOf("", {{0.0, 0.0}, {1001.0, 0.0}}), "A fence line must be at most 1000 m long.");

    SiteBoundary low = fenceOf("", {{0.0, 0.0}, {5.0, 0.0}});
    low.height = 0.2;
    refused(low, "The fence height must be from 0.3 to 4 metres.");
    SiteBoundary tallWall = wall;
    tallWall.height = 4.5;
    refused(tallWall, "The boundary wall height must be from 0.3 to 4 metres.");
    SiteBoundary thin = wall;
    thin.thickness = 0.01;
    refused(thin, "The boundary wall thickness must be from 0.02 to 1 metre.");
    SiteBoundary unknown = fenceOf("", {{0.0, 0.0}, {5.0, 0.0}});
    unknown.style = "not_a_style";
    refused(unknown, "There is no railing style \"not_a_style\".");
    SiteBoundary tallGlass = fenceOf("", {{0.0, 0.0}, {5.0, 0.0}});
    tallGlass.style = "glass";
    tallGlass.height = 2.0;
    refused(tallGlass, "A fence of Glass panels must be from 0.3 to 1.5 m tall.");
    SiteBoundary badMaterial = fenceOf("", {{0.0, 0.0}, {5.0, 0.0}});
    badMaterial.material = "bad name";
    refused(badMaterial, "The fence material \"bad name\" is not a valid name.");
}

TEST_CASE("checkSiteBoundary keeps every gate on one straight piece and apart from the others", "[site]")
{
    SiteBoundary fence = fenceOf("", {{0.0, 0.0}, {5.0, 0.0}, {5.0, 5.0}});
    fence.gates = {gateOf("", 2.5), gateOf("g2", 7.5, 2.0)};
    CHECK(checkSiteBoundary(fence).ok());

    const auto refusedWith = [&](std::vector<Gate> gates, const std::string& message) {
        SiteBoundary b = fence;
        b.gates = std::move(gates);
        const Status s = checkSiteBoundary(b);
        CHECK(s.code == ErrorCode::InvalidValue);
        CHECK(s.message == message);
    };
    refusedWith({gateOf("g1", 4.8)}, "The gate g1 must lie wholly on one straight piece of the fence line.");
    refusedWith({gateOf("g1", 0.2)}, "The gate g1 must lie wholly on one straight piece of the fence line.");
    refusedWith({gateOf("g1", 9.8)}, "The gate g1 must lie wholly on one straight piece of the fence line.");
    refusedWith({gateOf("", 2.5, 0.4)}, "The gate width must be from 0.5 to 6 metres.");
    refusedWith({gateOf("", std::numeric_limits<double>::quiet_NaN())}, "The gate offset must be a finite number.");
    refusedWith({gateOf("g1", 2.0), gateOf("g2", 2.8)}, "Two gates of the fence overlap.");
    refusedWith({gateOf("1bad", 2.5)}, "The gate 1bad has an id that is not valid.");
    Gate painted = gateOf("g1", 2.5);
    painted.material = "x y";
    refusedWith({painted}, "The gate material \"x y\" is not a valid name.");

    // Gates that only touch end to end are fine.
    SiteBoundary touching = fence;
    touching.gates = {gateOf("g1", 1.0, 2.0), gateOf("g2", 3.0, 2.0)};
    CHECK(checkSiteBoundary(touching).ok());
}

TEST_CASE("checkSiteSurface, checkSiteGround and checkFoundation take the plan format's ranges", "[site]")
{
    CHECK(checkSiteSurface(surfaceOf("", rectangle(0.0, 0.0, 2.0, 1.0))).ok());
    CHECK(checkSiteSurface(surfaceOf("", rectangle(0.0, 0.0, 2.0, 1.0), SiteSurfaceKind::Lawn, 0.0)).ok());
    const auto surfaceRefused = [](const SiteSurface& surface, const std::string& message) {
        const Status s = checkSiteSurface(surface);
        CHECK(s.code == ErrorCode::InvalidValue);
        CHECK(s.message == message);
    };
    surfaceRefused(surfaceOf("", {{0.0, 0.0}, {1.0, 0.0}}), "A surface outline needs at least three points.");
    surfaceRefused(surfaceOf("", rectangle(0.0, 0.0, 0.05, 0.05)), "The surface outline must enclose more than 0.01 square metres.");
    surfaceRefused(surfaceOf("", rectangle(0.0, 0.0, 2.0, 1.0), SiteSurfaceKind::Paving, 0.6),
                   "The surface thickness must be from 0 to 0.5 metres.");
    surfaceRefused(surfaceOf("", {{0.0, 0.0}, {1.0, std::numeric_limits<double>::quiet_NaN()}, {1.0, 1.0}}),
                   "The surface outline points must be finite numbers.");

    SiteGround ground;
    CHECK(checkSiteGround(ground).ok());
    ground.margin = -1.0;
    CHECK(checkSiteGround(ground).message == "The ground margin must be from 0 to 500 metres.");
    ground.margin = 501.0;
    CHECK(checkSiteGround(ground).code == ErrorCode::InvalidValue);
    ground.margin = 10.0;
    ground.material = "";
    CHECK(checkSiteGround(ground).message == "The ground material \"\" is not a valid name.");

    Foundation foundation;
    CHECK(checkFoundation(foundation).ok());
    foundation.height = 0.04;
    CHECK(checkFoundation(foundation).message == "The foundation height must be from 0.05 to 2 metres.");
    foundation.height = 2.1;
    CHECK(checkFoundation(foundation).code == ErrorCode::InvalidValue);
    foundation.height = 0.45;
    foundation.stepOut = 0.31;
    CHECK(checkFoundation(foundation).message == "The foundation step out must be from 0 to 0.3 metres.");
    foundation.stepOut = 0.0;
    CHECK(checkFoundation(foundation).ok());
}

TEST_CASE("boundaryLength adds up the pieces of the line", "[site]")
{
    CHECK(boundaryLength(fenceOf("", {{0.0, 0.0}, {3.0, 0.0}, {3.0, 4.0}})) == Approx(7.0));
    CHECK(boundaryLength(fenceOf("", rectangle(0.0, 0.0, 4.0, 4.0), true)) == Approx(16.0));
    CHECK(boundaryLength(fenceOf("", {{0.0, 0.0}, {4.0, 0.0}, {4.0, 4.0}, {0.0, 4.0}, {0.0, 0.0}})) == Approx(16.0));
    CHECK(boundaryLength(fenceOf("", {{0.0, 0.0}})) == Approx(0.0));
}

TEST_CASE("the site and foundation makers are registered in the existing groups", "[site][parts]")
{
    const PartMaker* site = maker("site");
    REQUIRE(site != nullptr);
    CHECK(site->order() == 70);
    CHECK(site->kinds() == std::vector<std::string>{"site", "gate"});
    CHECK(site->exportGroup() == "surfaces");
    const PartMaker* foundation = maker("foundation");
    REQUIRE(foundation != nullptr);
    CHECK(foundation->order() == 60);
    CHECK(foundation->kinds() == std::vector<std::string>{"foundation"});
    CHECK(foundation->exportGroup() == "structure");

    const std::vector<ExportGroup> groups = automaticExportGroups(buildProject());
    const auto holds = [&](const std::string& group, const std::string& kind) {
        const auto g = std::find_if(groups.begin(), groups.end(), [&](const ExportGroup& e) { return e.id == group; });
        return g != groups.end() && std::find(g->members.begin(), g->members.end(), ExportMember{kind, ""}) != g->members.end();
    };
    CHECK(holds("surfaces", "site"));
    CHECK(holds("surfaces", "gate"));
    CHECK(holds("structure", "foundation"));
    CHECK(std::none_of(groups.begin(), groups.end(), [](const ExportGroup& g) { return g.id == "site"; }));
}

TEST_CASE("nothing is made for the site while it is empty and the ground is off", "[site][parts]")
{
    const PartOutput out = siteParts(buildProject());
    CHECK(out.parts.empty());
    CHECK(out.problems.empty());
    CHECK(foundationParts(buildProject()).parts.empty());
}

TEST_CASE("the ground covers everything built plus margin with a hole for the building", "[site][parts]")
{
    // The square's footprint runs from -0.1 to 4.1 each way.
    const Project project = groundProject(2.0);
    const PartOutput out = siteParts(project);
    CHECK(out.problems.empty());
    const BuildPart* ground = partNamed(out, "Site_Ground");
    REQUIRE(ground != nullptr);
    CHECK(ground->kind == "site");
    CHECK(ground->id == "ground");
    CHECK_FALSE(ground->bevel);
    CHECK(ground->prisms.empty());
    REQUIRE(ground->faces.size() == 1);
    CHECK(ground->faces[0].slot == partSlot(project, Surface::Ground, std::nullopt).slot);
    CHECK(ground->faces[0].holes.size() == 1);
    for (const Vec3& p : ground->faces[0].outline) CHECK(p.z == Approx(0.0));
    CHECK(faceArea(*ground) == Approx(8.2 * 8.2 - 4.2 * 4.2).margin(1e-4));
    requireClosedAndPlanar(*ground);

    double collisionArea = 0.0;
    for (const CollisionPiece& piece : ground->collision) {
        CHECK(piece.bottom == Approx(-kGroundDepth));
        CHECK(piece.top == Approx(0.0));
        collisionArea += signedArea(piece.outline);
    }
    CHECK(collisionArea == Approx(8.2 * 8.2 - 4.2 * 4.2).margin(1e-4));

    Project withMaterial = groundProject(2.0);
    withMaterial.plan.site.ground.material = "grass";
    const PartOutput grassOut = siteParts(withMaterial);
    const BuildPart* grass = partNamed(grassOut, "Site_Ground");
    REQUIRE(grass != nullptr);
    CHECK(grass->faces[0].slot == partSlot(withMaterial, Surface::Ground, std::string("grass")).slot);
}

TEST_CASE("the ground is cut where paths, skirted decks, the foundation band and basements stand", "[site][parts]")
{
    SECTION("a path")
    {
        Project project = groundProject(2.0);
        project.plan.site.surfaces.push_back(surfaceOf("ss1", rectangle(4.1, 1.0, 6.0, 2.0)));
        const PartOutput out = siteParts(project);
        const BuildPart* ground = partNamed(out, "Site_Ground");
        REQUIRE(ground != nullptr);
        // The bounds now reach x = 6, so the ground runs from -2.1 to 8 across.
        CHECK(faceArea(*ground) == Approx(10.1 * 8.2 - 4.2 * 4.2 - 1.9).margin(1e-4));
        requireClosedAndPlanar(*ground);
    }
    SECTION("a skirted deck, not one without a skirt")
    {
        Project project = groundProject(2.0);
        Deck deck;
        deck.id = "dk1";
        deck.outline = rectangle(4.1, 0.0, 7.0, 2.0);
        project.plan.floors[0].decks.push_back(deck);
        const PartOutput skirtedOut = siteParts(project);
        const BuildPart* skirted = partNamed(skirtedOut, "Site_Ground");
        REQUIRE(skirted != nullptr);
        const double box = 11.1 * 8.2 - 4.2 * 4.2;
        CHECK(faceArea(*skirted) == Approx(box - (2.9 - 2 * kSkirtInset) * (2.0 - 2 * kSkirtInset)).margin(1e-4));
        project.plan.floors[0].decks[0].skirt = false;
        const PartOutput openOut = siteParts(project);
        const BuildPart* open = partNamed(openOut, "Site_Ground");
        REQUIRE(open != nullptr);
        CHECK(faceArea(*open) == Approx(box).margin(1e-4));
    }
    SECTION("the foundation band")
    {
        Project project = groundProject(2.0);
        project.plan.foundation.enabled = true;
        project.plan.foundation.stepOut = 0.03;
        const PartOutput out = siteParts(project);
        const BuildPart* ground = partNamed(out, "Site_Ground");
        REQUIRE(ground != nullptr);
        // The hole is the footprint and the band; where the band is cut at the door and its casing the ground goes on.
        CHECK(faceArea(*ground) == Approx(8.2 * 8.2 - 4.26 * 4.26 + (0.9 + 2.0 * 0.07) * 0.03).margin(1e-4));
    }
    SECTION("a floor below ground")
    {
        Project project = groundProject(2.0);
        Floor basement = squareFloorWithWalls();
        basement.id = "fb";
        basement.name = "Basement";
        for (Point& p : basement.points) {
            p.id = "b" + p.id;
            p.x *= 2.0;
        }
        for (Wall& w : basement.walls) {
            w.id = "b" + w.id;
            w.from = "b" + w.from;
            w.to = "b" + w.to;
        }
        Room room;
        room.id = "rb";
        room.walls = {"bw1", "bw2", "bw3", "bw4"};
        basement.rooms.push_back(room);
        project.plan.floors.insert(project.plan.floors.begin(), basement);
        project.plan.groundFloor = "f1";
        requirePlanValid(project.plan);
        const PartOutput out = siteParts(project);
        const BuildPart* ground = partNamed(out, "Site_Ground");
        REQUIRE(ground != nullptr);
        // The basement runs from -0.1 to 8.1 across, so the ground does too, and its hole is the basement's.
        CHECK(faceArea(*ground) == Approx(12.2 * 8.2 - 8.2 * 4.2).margin(1e-4));
    }
}

TEST_CASE("site surfaces are cut back from the building and the later one wins", "[site][parts]")
{
    Project project = buildProject();
    project.plan.site.surfaces = {surfaceOf("ss1", rectangle(5.0, 0.0, 8.0, 2.0), SiteSurfaceKind::Driveway, 0.1),
                                  surfaceOf("ss2", rectangle(6.0, 1.0, 9.0, 3.0), SiteSurfaceKind::Lawn, 0.0)};
    const PartOutput out = siteParts(project);
    CHECK(out.problems.empty());
    const BuildPart* drive = partNamed(out, "ss1_Surface");
    const BuildPart* lawn = partNamed(out, "ss2_Surface");
    REQUIRE(drive != nullptr);
    REQUIRE(lawn != nullptr);
    CHECK(drive->kind == "site");
    CHECK(drive->id == "ss1");
    CHECK(drive->faces.empty());
    CHECK(prismArea(*drive) == Approx(6.0 - 2.0).margin(1e-4));
    for (const PartPrism& prism : drive->prisms) {
        CHECK(prism.bottom == Approx(0.0));
        CHECK(prism.top == Approx(0.1));
        CHECK(prism.slot == partSlot(project, Surface::Paving, std::nullopt).slot);
    }
    for (const CollisionPiece& piece : drive->collision) {
        CHECK(piece.bottom == Approx(-kGroundDepth));
        CHECK(piece.top == Approx(0.1));
    }
    requireClosedAndPlanar(*drive);

    // A lawn with no thickness is one face on the ground in the ground slot.
    CHECK(lawn->prisms.empty());
    REQUIRE(lawn->faces.size() == 1);
    CHECK(lawn->faces[0].slot == partSlot(project, Surface::Ground, std::nullopt).slot);
    CHECK(faceArea(*lawn) == Approx(6.0).margin(1e-4));
    CHECK_FALSE(lawn->bevel);
    requireClosedAndPlanar(*lawn);
}

TEST_CASE("a path that reaches under the building is cut back with a warning", "[site][parts]")
{
    Project project = buildProject();
    project.plan.site.surfaces = {surfaceOf("ss1", rectangle(3.0, 1.0, 6.0, 2.0))};
    const PartOutput out = siteParts(project);
    const std::vector<BuildProblem> found = withCode(out.problems, "site_overlaps_building");
    REQUIRE(found.size() == 1);
    CHECK(found[0].severity == BuildSeverity::Warning);
    CHECK(found[0].object == "ss1");
    CHECK(found[0].floor.empty());
    CHECK(found[0].step == kCheckStep);
    CHECK(found[0].message == "Site surface ss1 reaches under the building on Floor 1, so that part is left out.");
    const BuildPart* path = partNamed(out, "ss1_Surface");
    REQUIRE(path != nullptr);
    CHECK(prismArea(*path) == Approx(1.9).margin(1e-4));
}

TEST_CASE("a path wholly inside the building or crossing itself is left out", "[site][parts]")
{
    Project inside = buildProject();
    inside.plan.site.surfaces = {surfaceOf("ss1", rectangle(1.0, 1.0, 3.0, 2.0))};
    const PartOutput a = siteParts(inside);
    CHECK(partNamed(a, "ss1_Surface") == nullptr);
    CHECK(withCode(a.problems, "site_overlaps_building").size() == 1);
    const std::vector<BuildProblem> gone = withCode(a.problems, "site_outline_invalid");
    REQUIRE(gone.size() == 1);
    CHECK(gone[0].severity == BuildSeverity::Error);
    CHECK(gone[0].message == "Site surface ss1 lies wholly under the building or later surfaces, so it is left out.");

    Project crossed = buildProject();
    crossed.plan.site.surfaces = {surfaceOf("ss1", {{5.0, 0.0}, {8.0, 0.0}, {8.0, 2.0}, {6.0, -1.0}})};
    const PartOutput b = siteParts(crossed);
    CHECK(b.parts.empty());
    REQUIRE(b.problems.size() == 1);
    CHECK(b.problems[0].code == "site_outline_invalid");
    CHECK(b.problems[0].message == "Site surface ss1 has an outline that crosses itself or has no area, so it is left out.");
}

TEST_CASE("a closed fence goes all round in its railing style with a collision box per run", "[site][parts]")
{
    Project project = buildProject();
    project.plan.site.boundaries = {fenceOf("sb1", rectangle(-3.0, -3.0, 7.0, 7.0), true)};
    const PartOutput out = siteParts(project);
    CHECK(out.problems.empty());
    const BuildPart* fence = partNamed(out, "sb1_Fence");
    REQUIRE(fence != nullptr);
    CHECK(fence->kind == "site");
    CHECK(fence->id == "sb1");
    CHECK_FALSE(fence->bevel);
    CHECK_FALSE(fence->prisms.empty());
    REQUIRE(fence->collision.size() == 4);
    for (const CollisionPiece& piece : fence->collision) {
        CHECK(piece.bottom == Approx(0.0));
        CHECK(piece.top == Approx(1.2));
    }
    for (const PartPrism& prism : fence->prisms) {
        CHECK(prism.slot == partSlot(project, Surface::Fence, std::nullopt).slot);
        CHECK(prism.bottom >= -1e-9);
        CHECK(prism.top <= 1.2 + 1e-9);
    }
    requireClosedAndPlanar(*fence);
    const auto [low, high] = xRange(*fence);
    CHECK(low == Approx(-3.0).margin(0.1));
    CHECK(high == Approx(7.0).margin(0.1));
}

TEST_CASE("a gate leaves its width open in the fence and gets its own leaf", "[site][parts]")
{
    Project project = buildProject();
    SiteBoundary fence = fenceOf("sb1", {{5.0, -2.0}, {15.0, -2.0}});
    fence.gates = {gateOf("g1", 5.0, 1.0)};
    fence.material = "painted_wood";
    project.plan.site.boundaries = {fence};
    const PartOutput out = siteParts(project);
    CHECK(out.problems.empty());
    const BuildPart* built = partNamed(out, "sb1_Fence");
    REQUIRE(built != nullptr);
    // Nothing of the fence stands in the gap from x = 9.5 to 10.5.
    for (const PartPrism& prism : built->prisms) {
        double low = 1e9, high = -1e9;
        for (const Vec2& p : prism.outline) {
            low = std::min(low, p.x);
            high = std::max(high, p.x);
        }
        CHECK((high <= 9.5 + 1e-6 || low >= 10.5 - 1e-6));
    }
    // Both sides of the gap end in a post, so two runs of collision.
    CHECK(built->collision.size() == 2);

    const BuildPart* leaf = partNamed(out, "g1_Gate");
    REQUIRE(leaf != nullptr);
    CHECK(leaf->kind == "gate");
    CHECK(leaf->id == "g1");
    CHECK_FALSE(leaf->prisms.empty());
    for (const PartPrism& prism : leaf->prisms) {
        CHECK(prism.slot == partSlot(project, Surface::Fence, std::string("painted_wood")).slot);
        CHECK(prism.top <= 1.2 + 1e-9);
        for (const Vec2& p : prism.outline) {
            CHECK(p.x >= 9.5 - 1e-6);
            CHECK(p.x <= 10.5 + 1e-6);
        }
    }
    REQUIRE(leaf->collision.size() == 1);
    CHECK(leaf->collision[0].top == Approx(1.2));
    requireClosedAndPlanar(*leaf);
}

TEST_CASE("a sliding gate runs on a track beside the line", "[site][parts]")
{
    Project project = buildProject();
    SiteBoundary fence = fenceOf("sb1", {{5.0, -2.0}, {15.0, -2.0}});
    Gate gate = gateOf("g1", 5.0, 3.0);
    gate.sliding = true;
    fence.gates = {gate};
    project.plan.site.boundaries = {fence};
    const PartOutput out = siteParts(project);
    const BuildPart* leaf = partNamed(out, "g1_Gate");
    REQUIRE(leaf != nullptr);
    double lowest = 1e9;
    for (const PartPrism& prism : leaf->prisms) lowest = std::min(lowest, prism.bottom);
    CHECK(lowest == Approx(0.0));
    requireClosedAndPlanar(*leaf);
}

TEST_CASE("a gate on a closed fence leaves the rest joined through the first point", "[site][parts]")
{
    Project project = buildProject();
    SiteBoundary fence = fenceOf("sb1", rectangle(-3.0, -3.0, 7.0, 7.0), true);
    fence.gates = {gateOf("g1", 5.0, 1.0)};
    project.plan.site.boundaries = {fence};
    const PartOutput out = siteParts(project);
    CHECK(out.problems.empty());
    const BuildPart* built = partNamed(out, "sb1_Fence");
    REQUIRE(built != nullptr);
    // The fence is one line from the gate round the three other sides and back along the first side to the
    // gate: five runs.
    CHECK(built->collision.size() == 5);
    CHECK(partNamed(out, "g1_Gate") != nullptr);
}

TEST_CASE("a gate off its line or over another gate is left out with an error", "[site][parts]")
{
    Project project = buildProject();
    SiteBoundary fence = fenceOf("sb1", {{5.0, -2.0}, {10.0, -2.0}, {10.0, -8.0}});
    fence.gates = {gateOf("g1", 4.8, 1.0), gateOf("g2", 2.0, 1.0), gateOf("g3", 2.5, 1.0)};
    project.plan.site.boundaries = {fence};
    const PartOutput out = siteParts(project);
    const std::vector<BuildProblem> found = withCode(out.problems, "gate_off_boundary");
    REQUIRE(found.size() == 2);
    CHECK(found[0].object == "g1");
    CHECK(found[0].severity == BuildSeverity::Error);
    CHECK(found[0].message == "Gate g1 does not lie wholly on one straight piece of sb1, so it is left out.");
    CHECK(found[1].object == "g3");
    CHECK(found[1].message == "Gate g3 overlaps another gate of sb1, so it is left out.");
    CHECK(partNamed(out, "g1_Gate") == nullptr);
    CHECK(partNamed(out, "g2_Gate") != nullptr);
    CHECK(partNamed(out, "g3_Gate") == nullptr);
    CHECK(partNamed(out, "sb1_Fence") != nullptr);
}

TEST_CASE("a boundary wall is a solid wall with a wider coping in its slot", "[site][parts]")
{
    Project project = buildProject();
    SiteBoundary wall = fenceOf("sb1", {{6.0, -2.0}, {6.0, 6.0}});
    wall.kind = BoundaryKind::Wall;
    wall.height = 1.8;
    wall.thickness = 0.2;
    project.plan.site.boundaries = {wall};
    const PartOutput out = siteParts(project);
    CHECK(out.problems.empty());
    const BuildPart* built = partNamed(out, "sb1_Wall");
    REQUIRE(built != nullptr);
    CHECK(built->kind == "site");
    CHECK(built->bevel);
    REQUIRE(built->prisms.size() == 2);
    double top = 0.0;
    for (const PartPrism& prism : built->prisms) {
        CHECK(prism.slot == partSlot(project, Surface::BoundaryWall, std::nullopt).slot);
        top = std::max(top, prism.top);
    }
    CHECK(top == Approx(1.8));
    const auto [low, high] = xRange(*built);
    CHECK(low == Approx(6.0 - 0.13));
    CHECK(high == Approx(6.0 + 0.13));
    CHECK(built->prisms[0].bottom == Approx(0.0));
    CHECK(built->prisms[0].top == Approx(1.74));
    requireClosedAndPlanar(*built);
}

TEST_CASE("boundaries that meet stop at the stronger one instead of standing in it", "[site][parts]")
{
    // A 1.6 m wall along y = -2 from x 5 to 15, a 2 m pier 0.5 thick on it at x 9.8 to 10.2, and a fence that
    // starts at the wall's end and runs away from it.
    Project project = buildProject();
    SiteBoundary wall = fenceOf("sb1", {{5.0, -2.0}, {15.0, -2.0}});
    wall.kind = BoundaryKind::Wall;
    wall.height = 1.6;
    wall.thickness = 0.2;
    SiteBoundary pier = fenceOf("sb2", {{9.8, -2.0}, {10.2, -2.0}});
    pier.kind = BoundaryKind::Wall;
    pier.height = 2.0;
    pier.thickness = 0.5;
    SiteBoundary fence = fenceOf("sb3", {{15.0, -2.0}, {15.0, -6.0}});
    project.plan.site.boundaries = {wall, pier, fence};
    const PartOutput out = siteParts(project);
    const BuildPart* low = partNamed(out, "sb1_Wall");
    const BuildPart* high = partNamed(out, "sb2_Wall");
    const BuildPart* bars = partNamed(out, "sb3_Fence");
    REQUIRE(low != nullptr);
    REQUIRE(high != nullptr);
    REQUIRE(bars != nullptr);
    // Nothing of the lower wall stands in the pier, which keeps its whole length.
    for (const PartPrism& prism : low->prisms) {
        double from = 1e9, to = -1e9;
        for (const Vec2& p : prism.outline) {
            from = std::min(from, p.x);
            to = std::max(to, p.x);
        }
        CHECK((to <= 9.8 + 1e-6 || from >= 10.2 - 1e-6));
    }
    CHECK(xRange(*high).first == Approx(9.8).margin(1e-6));
    CHECK(xRange(*high).second == Approx(10.2).margin(1e-6));
    // The fence stops clear of the wall: world y is the plan's turned round, so the fence runs from the wall's face at
    // y = 2.1 towards y = 6, starting kFenceClearance past it.
    for (const PartPrism& prism : bars->prisms) {
        for (const Vec2& p : prism.outline) CHECK(p.y >= 2.1 - 1e-6);
    }
    requireClosedAndPlanar(*low);
}

TEST_CASE("surfaces are cut round boundary walls and low decks, and a gate stands on the surface", "[site][parts]")
{
    Project project = buildProject();
    SiteBoundary wall = fenceOf("sb1", {{5.0, -2.0}, {15.0, -2.0}});
    wall.kind = BoundaryKind::Wall;
    wall.height = 1.6;
    wall.thickness = 0.2;
    Gate gate = gateOf("g1", 5.0, 3.0);
    gate.sliding = true;
    wall.gates = {gate};
    project.plan.site.boundaries = {wall};
    project.plan.site.surfaces = {surfaceOf("ss1", rectangle(6.0, -3.0, 14.0, 1.0), SiteSurfaceKind::Driveway, 0.03)};
    Deck deck;
    deck.id = "dk1";
    deck.outline = rectangle(12.0, 0.0, 14.0, 1.0);
    deck.top = 0.02;
    deck.thickness = 0.1;
    deck.skirt = false;
    project.plan.floors[0].decks.push_back(deck);
    const PartOutput out = siteParts(project);
    const BuildPart* drive = partNamed(out, "ss1_Surface");
    REQUIRE(drive != nullptr);
    // The driveway loses the wall's band on both sides of the 3 m gate (2.5 m and 2.5 m by 0.2 m) and the deck.
    CHECK(prismArea(*drive) == Approx(8.0 * 4.0 - 2.0 * 2.5 * 0.2 - 2.0 * 1.0).margin(1e-4));
    requireClosedAndPlanar(*drive);
    // The sliding gate's track sits on the driveway's top.
    const BuildPart* leaf = partNamed(out, "g1_Gate");
    REQUIRE(leaf != nullptr);
    double lowest = 1e9;
    for (const PartPrism& prism : leaf->prisms) lowest = std::min(lowest, prism.bottom);
    CHECK(lowest == Approx(0.03));
}

TEST_CASE("the ground stops at a deck that reaches into it", "[site][parts]")
{
    Project project = groundProject(2.0);
    Deck deck;
    deck.id = "dk1";
    deck.outline = rectangle(4.1, 0.0, 7.0, 2.0);
    deck.top = 0.05;
    deck.thickness = 0.12;
    deck.skirt = false;
    project.plan.floors[0].decks.push_back(deck);
    const PartOutput out = siteParts(project);
    const BuildPart* ground = partNamed(out, "Site_Ground");
    REQUIRE(ground != nullptr);
    CHECK(faceArea(*ground) == Approx(11.1 * 8.2 - 4.2 * 4.2 - 2.9 * 2.0).margin(1e-4));
}

TEST_CASE("a boundary that crosses the building is built with a warning", "[site][parts]")
{
    Project project = buildProject();
    project.plan.site.boundaries = {fenceOf("sb1", {{-2.0, 2.0}, {6.0, 2.0}})};
    const PartOutput out = siteParts(project);
    const std::vector<BuildProblem> found = withCode(out.problems, "site_overlaps_building");
    REQUIRE(found.size() == 1);
    CHECK(found[0].object == "sb1");
    CHECK(found[0].message == "Fence sb1 crosses the building on Floor 1.");
    CHECK(partNamed(out, "sb1_Fence") != nullptr);

    // A fence that meets the outer wall face is fine.
    project.plan.site.boundaries = {fenceOf("sb1", {{4.1, 2.0}, {9.0, 2.0}})};
    CHECK(withCode(siteParts(project).problems, "site_overlaps_building").empty());
}

TEST_CASE("a fence in a style that is not installed is built with posts and rails", "[site][parts]")
{
    Project project = buildProject();
    SiteBoundary fence = fenceOf("sb1", {{5.0, -2.0}, {9.0, -2.0}});
    fence.style = "not_installed";
    project.plan.site.boundaries = {fence};
    const PartOutput out = siteParts(project);
    const std::vector<BuildProblem> found = withCode(out.problems, "railing_style_unknown");
    REQUIRE(found.size() == 1);
    CHECK(found[0].severity == BuildSeverity::Warning);
    CHECK(partNamed(out, "sb1_Fence") != nullptr);
}

TEST_CASE("the foundation band runs round the outer walls and is cut at the door", "[site][parts]")
{
    Project project = buildProject();
    project.plan.foundation.enabled = true;
    project.plan.foundation.height = 0.45;
    project.plan.foundation.stepOut = 0.03;
    const PartOutput out = foundationParts(project);
    CHECK(out.problems.empty());
    REQUIRE(out.parts.size() == 1);
    const BuildPart& band = out.parts[0];
    CHECK(band.object == "Foundation");
    CHECK(band.kind == "foundation");
    CHECK(band.id == "foundation");
    // The ring from 4.2 to 4.26 square, less the door's 0.9 m on w1 and its 0.07 m casing on each side, so the casing
    // reaches the ground beside the band and not inside it.
    CHECK(prismArea(band) == Approx(4.26 * 4.26 - 4.2 * 4.2 - (0.9 + 2.0 * 0.07) * 0.03).margin(1e-4));
    for (const PartPrism& prism : band.prisms) {
        CHECK(prism.bottom == Approx(0.0));
        CHECK(prism.top == Approx(0.45));
        CHECK(prism.slot == partSlot(project, Surface::Foundation, std::nullopt).slot);
        for (const Vec2& p : prism.outline) {
            // Nothing of the band lies where the door at x 1.55 to 2.45 meets the ground (world y 0 side).
            CHECK_FALSE((p.x > 1.56 && p.x < 2.44 && p.y > 0.0));
        }
    }
    double collisionArea = 0.0;
    for (const CollisionPiece& piece : band.collision) {
        CHECK(piece.top == Approx(0.45));
        collisionArea += signedArea(piece.outline);
    }
    CHECK(collisionArea == Approx(prismArea(band)).margin(1e-4));
    requireClosedAndPlanar(band);
}

TEST_CASE("a door without a casing cuts the foundation band only at its width", "[site][parts]")
{
    Project project = buildProject();
    project.plan.foundation.enabled = true;
    project.plan.foundation.height = 0.45;
    project.plan.foundation.stepOut = 0.03;
    project.settings.trim.casing.enabled = false;
    const PartOutput out = foundationParts(project);
    REQUIRE(out.parts.size() == 1);
    CHECK(prismArea(out.parts[0]) == Approx(4.26 * 4.26 - 4.2 * 4.2 - 0.9 * 0.03).margin(1e-4));
}

TEST_CASE("the foundation band is left out behind cladding that covers it", "[site][parts][cladding]")
{
    Project project = buildProject();
    project.plan.foundation.enabled = true;
    project.plan.foundation.height = 0.45;
    project.plan.foundation.stepOut = 0.03;
    const auto bandArea = [&] {
        const PartOutput out = foundationParts(project);
        REQUIRE(out.parts.size() == 1);
        return prismArea(out.parts[0]);
    };
    const double bare = bandArea();
    CladdingZone zone;
    zone.id = "cl1";
    zone.start = 1.0;
    zone.end = 3.0;
    zone.top = 2.0;
    zone.depth = 0.03;
    // Wall w3 has an outside face on one of its sides only.
    const auto cut = [&] {
        double most = 0.0;
        for (const WallSide side : {WallSide::Left, WallSide::Right}) {
            zone.side = side;
            project.plan.floors[0].walls[2].cladding = {zone};
            most = std::max(most, bare - bandArea());
        }
        return most;
    };
    CHECK(cut() == Approx(2.0 * 0.03).margin(1e-4));
    // Cladding that ends below the band's top, starts above the ground or is thinner than the band leaves it whole.
    zone.top = 0.3;
    CHECK(cut() == Approx(0.0).margin(1e-6));
    zone.top = 2.0;
    zone.bottom = 0.2;
    CHECK(cut() == Approx(0.0).margin(1e-6));
    zone.bottom = 0.0;
    zone.depth = 0.02;
    CHECK(cut() == Approx(0.0).margin(1e-6));
}

TEST_CASE("the foundation band stands a little out even with no step out", "[site][parts]")
{
    Project project = buildProject();
    project.plan.foundation.enabled = true;
    project.plan.foundation.stepOut = 0.0;
    project.plan.foundation.material = "concrete";
    project.settings.trim.casing.enabled = false;
    const PartOutput out = foundationParts(project);
    REQUIRE(out.parts.size() == 1);
    CHECK(prismArea(out.parts[0]) == Approx(4.21 * 4.21 - 4.2 * 4.2 - 0.9 * 0.005).margin(1e-4));
    CHECK(out.parts[0].prisms[0].slot == partSlot(project, Surface::Foundation, std::string("concrete")).slot);
}

TEST_CASE("the foundation band is only on the ground level floor", "[site][parts]")
{
    Project project = buildProject();
    project.plan.foundation.enabled = true;
    Floor upper = squareFloorWithWalls();
    upper.id = "f2";
    upper.name = "Floor 2";
    for (Point& p : upper.points) p.id = "q" + p.id.substr(1);
    for (Wall& w : upper.walls) {
        w.id = "v" + w.id.substr(1);
        w.from = "q" + w.from.substr(1);
        w.to = "q" + w.to.substr(1);
    }
    project.plan.floors.push_back(upper);
    CHECK(foundationParts(project, 0).parts.size() == 1);
    CHECK(foundationParts(project, 1).parts.empty());
    project.plan.groundFloor = "f2";
    CHECK(foundationParts(project, 0).parts.empty());
    CHECK(foundationParts(project, 1).parts.size() == 1);
}


TEST_CASE("boundaryLine measures the pieces and closes on a repeated first point", "[site]")
{
    const BoundaryLine open = boundaryLine(fenceOf("", {{0.0, 0.0}, {3.0, 0.0}, {3.0, 0.0}, {3.0, 4.0}}));
    CHECK_FALSE(open.closed);
    REQUIRE(open.points.size() == 3);
    CHECK(open.starts == std::vector<double>{0.0, 3.0});
    CHECK(open.lengths == std::vector<double>{3.0, 4.0});
    CHECK(open.length == Approx(7.0));

    const BoundaryLine loop = boundaryLine(fenceOf("", {{0.0, 0.0}, {4.0, 0.0}, {4.0, 4.0}, {0.0, 4.0}, {0.0, 0.0}}));
    CHECK(loop.closed);
    CHECK(loop.points.size() == 4);
    CHECK(loop.lengths.size() == 4);
    CHECK(loop.length == Approx(16.0));

    CHECK(boundaryLine(fenceOf("", {{0.0, 0.0}, {std::numeric_limits<double>::quiet_NaN(), 1.0}})).points.empty());
}

TEST_CASE("linePointAt, lineStretch and linePieceHolding walk the line", "[site]")
{
    const BoundaryLine open = boundaryLine(fenceOf("", {{0.0, 0.0}, {3.0, 0.0}, {3.0, 4.0}}));
    CHECK(linePointAt(open, 1.5) == Vec2{1.5, 0.0});
    CHECK(linePointAt(open, 5.0) == Vec2{3.0, 2.0});
    CHECK(linePointAt(open, -1.0) == Vec2{0.0, 0.0});
    CHECK(linePointAt(open, 99.0) == Vec2{3.0, 4.0});
    CHECK(lineStretch(open, 1.0, 5.0) == std::vector<Vec2>{{1.0, 0.0}, {3.0, 0.0}, {3.0, 2.0}});
    CHECK(lineStretch(open, 2.0, 2.0).empty());
    CHECK(linePieceHolding(open, 0.5, 2.5) == std::optional<std::size_t>(0));
    CHECK(linePieceHolding(open, 3.5, 7.0) == std::optional<std::size_t>(1));
    CHECK_FALSE(linePieceHolding(open, 2.5, 3.5));
    CHECK_FALSE(linePieceHolding(open, 6.5, 7.5));

    const BoundaryLine loop = boundaryLine(fenceOf("", rectangle(0.0, 0.0, 4.0, 4.0), true));
    CHECK(linePointAt(loop, 17.0) == Vec2{1.0, 0.0});
    CHECK(linePointAt(loop, -1.0) == Vec2{0.0, 1.0});
    CHECK(lineStretch(loop, 14.0, 18.0) == std::vector<Vec2>{{0.0, 2.0}, {0.0, 0.0}, {2.0, 0.0}});
}

TEST_CASE("placeOnLine finds the nearest place and its piece", "[site]")
{
    const BoundaryLine loop = boundaryLine(fenceOf("", rectangle(0.0, 0.0, 4.0, 4.0), true));
    const LinePlace place = placeOnLine(loop, {-0.5, 3.0});
    CHECK(place.piece == 3);
    CHECK(place.offset == Approx(13.0));
    CHECK(place.distance == Approx(0.5));
    CHECK(place.pieceStart == Approx(12.0));
    CHECK(place.pieceEnd == Approx(16.0));
    CHECK(std::isinf(placeOnLine(boundaryLine(fenceOf("", {{0.0, 0.0}})), {1.0, 1.0}).distance));
}

TEST_CASE("boundaryLayout places the gates and lists the stretches between them", "[site]")
{
    SiteBoundary fence = fenceOf("sb1", {{0.0, 0.0}, {10.0, 0.0}, {10.0, 5.0}});
    fence.gates = {gateOf("g1", 12.0, 1.0), gateOf("g2", 5.0, 1.0), gateOf("g3", 9.8, 1.0), gateOf("g4", 5.3, 1.0)};
    const BoundaryLayout layout = boundaryLayout(fence);
    REQUIRE(layout.gates.size() == 2);
    CHECK(layout.gates[0].index == 1);
    CHECK(layout.gates[0].from == Approx(4.5));
    CHECK(layout.gates[1].index == 0);
    CHECK(layout.offLine == std::vector<std::size_t>{2});
    CHECK(layout.overlapping == std::vector<std::size_t>{3});
    REQUIRE(layout.stretches.size() == 3);
    REQUIRE(layout.stretches[0].size() == 2);
    CHECK(layout.stretches[0][0] == Vec2{0.0, 0.0});
    CHECK(layout.stretches[0][1].x == Approx(4.5 - kGatePostRoom));
    CHECK(layout.stretches[1].front().x == Approx(5.5 + kGatePostRoom));
    CHECK(layout.stretches[1].back().y == Approx(1.5 - kGatePostRoom));
    CHECK(layout.stretches[2].back() == Vec2{10.0, 5.0});

    SiteBoundary wall = fence;
    wall.kind = BoundaryKind::Wall;
    CHECK(boundaryLayout(wall).stretches[0].back().x == Approx(4.5));

    const BoundaryLayout loop = boundaryLayout(fenceOf("sb2", rectangle(0.0, 0.0, 4.0, 4.0), true));
    REQUIRE(loop.stretches.size() == 1);
    CHECK(loop.stretches[0].size() == 5);
    CHECK(loop.stretches[0].front() == loop.stretches[0].back());
}

TEST_CASE("siteProblems gives the build problems of one site element", "[site]")
{
    Plan plan = buildProject().plan;
    SiteBoundary fence = fenceOf("sb1", {{-2.0, 2.0}, {6.0, 2.0}});
    fence.gates = {gateOf("g1", 7.9, 1.0), gateOf("g2", 7.0, 1.0)};
    plan.site.boundaries = {fence, fenceOf("sb2", {{6.0, 6.0}, {9.0, 6.0}})};
    plan.site.surfaces = {surfaceOf("ss1", rectangle(3.0, 1.0, 6.0, 2.0)), surfaceOf("ss2", rectangle(6.0, 5.0, 8.0, 7.0))};

    const std::vector<BuildProblem> ofFence = siteProblems(plan, "sb1");
    REQUIRE(ofFence.size() == 2);
    CHECK(ofFence[0].code == "site_overlaps_building");
    CHECK(ofFence[1].code == "gate_off_boundary");
    CHECK(ofFence[1].object == "g1");
    const std::vector<BuildProblem> ofGate = siteProblems(plan, "g1");
    REQUIRE(ofGate.size() == 1);
    CHECK(ofGate[0].code == "gate_off_boundary");
    CHECK(siteProblems(plan, "g2").empty());
    CHECK(siteProblems(plan, "sb2").empty());
    const std::vector<BuildProblem> ofPath = siteProblems(plan, "ss1");
    REQUIRE(ofPath.size() == 1);
    CHECK(ofPath[0].code == "site_overlaps_building");
    CHECK(siteProblems(plan, "ss2").empty());
    CHECK(siteProblems(plan, "w1").empty());
    CHECK(siteProblems(plan, "").empty());
}

namespace {

// The area of every prism of every surface part of a built project.
double surfacePrismArea(const BuildPlan& plan)
{
    double area = 0.0;
    for (const BuildPart& part : plan.siteParts) {
        if (part.kind == "site") area += prismArea(part);
    }
    return area;
}

// A building with paving, and what the paving covers once wall w3, whose outside face is at y = 4.1, carries cladding on
// a side.
double pavedAreaWithCladding(std::optional<WallSide> side, const std::vector<PlanXY>& paving = rectangle(-3.0, -3.0, 8.0, 8.0))
{
    Project project = buildProject();
    project.plan.site.surfaces = {surfaceOf("ss1", paving, SiteSurfaceKind::Paving, 0.1)};
    if (side) {
        CladdingZone zone;
        zone.id = "cl1";
        zone.side = *side;
        zone.start = 0.0;
        zone.end = 4.0;
        zone.bottom = 0.0;
        zone.top = 2.0;
        project.plan.floors[0].walls[2].cladding = {zone};
    }
    return surfacePrismArea(makeBuildPlan(project, {}));
}

}

TEST_CASE("paving is cut back round cladding that stands outside the wall", "[site][parts][cladding]")
{
    const double bare = pavedAreaWithCladding(std::nullopt);
    const double left = bare - pavedAreaWithCladding(WallSide::Left);
    const double right = bare - pavedAreaWithCladding(WallSide::Right);
    CHECK(std::max(left, right) == Approx(4.0 * kDefaultCladdingDepth).margin(1e-3));
    CHECK(std::min(left, right) == Approx(0.0).margin(1e-6));

    // Paving on the other side of the building keeps its whole area.
    const std::vector<PlanXY> across = rectangle(-3.0, -8.0, 8.0, -1.0);
    const double whole = pavedAreaWithCladding(std::nullopt, across);
    CHECK(pavedAreaWithCladding(WallSide::Left, across) == Approx(whole).margin(1e-6));
    CHECK(pavedAreaWithCladding(WallSide::Right, across) == Approx(whole).margin(1e-6));
}

TEST_CASE("paving is cut back round a band that starts at the ground", "[site][parts][band]")
{
    Project project = buildProject();
    project.plan.site.surfaces = {surfaceOf("ss1", rectangle(-3.0, -3.0, 8.0, 8.0), SiteSurfaceKind::Paving, 0.1)};
    const double bare = surfacePrismArea(makeBuildPlan(project, {}));
    FacadeBand band;
    band.height = 0.0;
    band.profileHeight = 0.2;
    band.profileDepth = 0.1;
    band.walls = {"w3"};
    band.id = "b1";
    project.plan.floors[0].bands = {band};
    const double cut = bare - surfacePrismArea(makeBuildPlan(project, {}));
    // The band is as long as the wall's outside face, corner to corner, and stands its depth out of it.
    CHECK(cut == Approx(4.2 * 0.1).margin(1e-3));

    // A band all round a building with no openings, its four corners included.
    project.plan.floors[0].openings.clear();
    project.plan.floors[0].bands[0].walls.clear();
    const double round = bare - surfacePrismArea(makeBuildPlan(project, {}));
    CHECK(round == Approx(4.0 * 4.2 * 0.1 + 4.0 * 0.1 * 0.1).margin(1e-3));
}

TEST_CASE("the site reaches the native build with its object names", "[site][parts][native]")
{
    Project project = groundProject(3.0);
    project.plan.foundation.enabled = true;
    SiteBoundary fence = fenceOf("sb1", rectangle(-4.0, -4.0, 9.0, 9.0), true);
    fence.gates = {gateOf("g1", 6.5, 1.2)};
    project.plan.site.boundaries = {fence};
    project.plan.site.surfaces = {surfaceOf("ss1", rectangle(1.5, -4.0, 2.5, -0.1))};
    requirePlanValid(project.plan);
    const auto built = plynth::test::buildNatively(project, "site-native");
    for (const char* object : {"Site_Ground", "sb1_Fence", "g1_Gate", "ss1_Surface", "Foundation"}) {
        INFO(object);
        CHECK(built->named(object) != nullptr);
    }
    CHECK(built->problems("part_invalid") == 0);
    CHECK(built->problems("site_outline_invalid") == 0);
    CHECK(built->problems("gate_off_boundary") == 0);
}

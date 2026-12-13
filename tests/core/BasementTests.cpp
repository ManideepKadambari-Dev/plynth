#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/BuildGeometry.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/BuildProblem.h>
#include <plynth/core/Collision.h>
#include <plynth/core/Command.h>
#include <plynth/core/Stairs.h>
#include <plynth/core/StairRailings.h>
#include <plynth/core/Storeys.h>
#include <plynth/core/commands/FloorCommands.h>
#include <plynth/core/commands/GroundCommands.h>
#include <plynth/core/commands/StairCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using Catch::Approx;

namespace {

// A floor with a closed rectangle of walls 0.2 thick from (x0, y0) to (x1, y1), with a room inside when asked.
Floor boxFloor(const std::string& id, const std::string& prefix, double x0, double y0, double x1, double y1, bool room,
               double ceiling = 3.0)
{
    Floor f;
    f.id = id;
    f.name = "Floor " + id;
    f.ceilingHeight = ceiling;
    f.points = {{prefix + "p1", x0, y0, 0.0}, {prefix + "p2", x1, y0, 0.0}, {prefix + "p3", x1, y1, 0.0}, {prefix + "p4", x0, y1, 0.0}};
    for (int i = 0; i < 4; ++i) {
        Wall w;
        w.id = prefix + "w" + std::to_string(i + 1);
        w.from = prefix + "p" + std::to_string(i + 1);
        w.to = prefix + "p" + std::to_string((i + 1) % 4 + 1);
        w.thickness = 0.2;
        f.walls.push_back(w);
    }
    if (room) {
        Room r;
        r.id = prefix + "r1";
        r.walls = {prefix + "w1", prefix + "w2", prefix + "w3", prefix + "w4"};
        f.rooms.push_back(r);
    }
    return f;
}

// A project with a basement b1 (ceiling 2.6, so a rise of 2.8) under a ground floor f1, both 4 m squares.
Project basementProject()
{
    Project project = makeNewProject();
    project.plan.floors = {boxFloor("b1", "b", 0.0, 0.0, 4.0, 4.0, true, 2.6), boxFloor("f1", "g", 0.0, 0.0, 4.0, 4.0, true)};
    project.plan.groundFloor = "f1";
    return project;
}

// A ramp on the plan at (x, y), climbing toward +y turned by rotation.
Stair rampAt(const std::string& id, double x, double y, double width = 3.0, double rotation = 0.0)
{
    Stair s;
    s.id = id;
    s.type = std::string(kRampStairId);
    s.x = x;
    s.y = y;
    s.width = width;
    s.rotation = rotation;
    return s;
}

// The problems with this code among a floor's stair problems.
std::vector<StairProblem> stairProblemsWith(const Plan& plan, const Floor& floor, const std::string& code)
{
    std::vector<StairProblem> out;
    for (const StairProblem& p : stairProblems(plan, floor)) {
        if (p.code == code) out.push_back(p);
    }
    return out;
}

// The build problems with this code.
std::vector<BuildProblem> buildProblemsWith(const BuildPlan& plan, const std::string& code)
{
    std::vector<BuildProblem> out;
    for (const BuildProblem& p : plan.problems) {
        if (p.code == code) out.push_back(p);
    }
    return out;
}

// The part with this object name that the site maker makes, or none.
std::optional<BuildPart> sitePart(const Project& project, const std::string& object)
{
    const PartMaker* site = nullptr;
    for (const PartMaker* m : allPartMakers()) {
        if (m->id() == "site") site = m;
    }
    REQUIRE(site != nullptr);
    const std::vector<double> levels = floorElevations(project.plan);
    const std::vector<FloorBuild> floors;
    PartInput input;
    input.project = &project;
    input.levels = &levels;
    input.floors = &floors;
    for (const BuildPart& part : site->siteParts(input).parts) {
        if (part.object == object) return part;
    }
    return std::nullopt;
}

// The area of every face of a part seen from above, the holes taken off.
double faceArea(const BuildPart& part)
{
    const auto flat = [](const std::vector<Vec3>& ring) {
        std::vector<Vec2> out;
        for (const Vec3& p : ring) out.push_back({p.x, p.y});
        return out;
    };
    double area = 0.0;
    for (const PartFace& face : part.faces) {
        area += signedArea(flat(face.outline));
        for (const auto& hole : face.holes) area += signedArea(flat(hole));
    }
    return area;
}

// A closed solid as points and faces, each face a list of point numbers in order round it.
struct Solid {
    std::vector<Vec3> points;
    std::vector<std::vector<std::size_t>> faces;
};

// Turns a sloped stair step into a solid the way the Blender side makes it: the outline at the bottom and at its
// top heights, one point where the two meet, a bottom face, a top face and a side face on each edge.
Solid solidOf(const StairStepBuild& step)
{
    Solid solid;
    const std::size_t n = step.outline.size();
    std::vector<std::size_t> top(n);
    for (const Vec2& p : step.outline) solid.points.push_back({p.x, p.y, step.bottom});
    for (std::size_t i = 0; i < n; ++i) {
        if (step.slopedTop[i] - step.bottom < 1e-9) {
            top[i] = i;
        } else {
            top[i] = solid.points.size();
            solid.points.push_back({step.outline[i].x, step.outline[i].y, step.slopedTop[i]});
        }
    }
    const auto add = [&](std::vector<std::size_t> face) {
        std::vector<std::size_t> clean;
        for (const std::size_t v : face) {
            if (clean.empty() || clean.back() != v) clean.push_back(v);
        }
        while (clean.size() > 1 && clean.back() == clean.front()) clean.pop_back();
        if (clean.size() >= 3) solid.faces.push_back(std::move(clean));
    };
    std::vector<std::size_t> bottom;
    for (std::size_t i = n; i-- > 0;) bottom.push_back(i);
    add(bottom);
    add(top);
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t j = (i + 1) % n;
        add({i, j, top[j], top[i]});
    }
    return solid;
}

// The difference of two points.
Vec3 minus(Vec3 a, Vec3 b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

// The cross product of two directions.
Vec3 cross(Vec3 a, Vec3 b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

// The dot product of two directions.
double dot(Vec3 a, Vec3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// Requires every face of a solid to lie in one plane and every edge to be shared by two faces running opposite
// ways, and returns its volume.
double requireClosedAndPlanar(const Solid& solid)
{
    std::map<std::pair<std::size_t, std::size_t>, int> edges;
    double volume = 0.0;
    for (const std::vector<std::size_t>& face : solid.faces) {
        Vec3 normal{0.0, 0.0, 0.0};
        for (std::size_t i = 0; i < face.size(); ++i) {
            const Vec3 a = solid.points[face[i]];
            const Vec3 b = solid.points[face[(i + 1) % face.size()]];
            normal.x += (a.y - b.y) * (a.z + b.z);
            normal.y += (a.z - b.z) * (a.x + b.x);
            normal.z += (a.x - b.x) * (a.y + b.y);
            ++edges[{face[i], face[(i + 1) % face.size()]}];
        }
        const double size = std::sqrt(dot(normal, normal));
        REQUIRE(size > 1e-9);
        const Vec3 unit{normal.x / size, normal.y / size, normal.z / size};
        const Vec3 origin = solid.points[face[0]];
        for (const std::size_t v : face) CHECK(std::fabs(dot(unit, minus(solid.points[v], origin))) < 1e-9);
        for (std::size_t i = 1; i + 1 < face.size(); ++i) {
            const Vec3 a = solid.points[face[0]];
            const Vec3 b = solid.points[face[i]];
            const Vec3 c = solid.points[face[i + 1]];
            volume += dot(a, cross(b, c)) / 6.0;
        }
    }
    for (const auto& [edge, count] : edges) {
        CHECK(count == 1);
        const auto back = edges.find({edge.second, edge.first});
        CHECK((back != edges.end() && back->second == 1));
    }
    return volume;
}

// A test stair type: a ramp three times as steep as a ramp may be.
class SteepRamp final : public StairType {
public:
    std::string_view id() const override { return "test_steep_ramp"; }
    std::string_view name() const override { return "Steep ramp"; }
    int sortKey() const override { return 900; }
    bool usesTurn() const override { return false; }

    // One sloped solid, its length a third of a ramp's.
    StairShape shape(const StairInput& input) const override
    {
        const double length = input.rise / (3.0 * kMaxRampSlope);
        const double half = input.width / 2.0;
        StairStep step;
        step.outline = {{-half, 0.0}, {half, 0.0}, {half, length}, {-half, length}};
        step.top = input.rise;
        step.slopedTop = {0.0, 0.0, input.rise, input.rise};
        StairShape shape;
        shape.steps.push_back(std::move(step));
        shape.walkLine = {{0.0, 0.0}, {0.0, length}};
        return shape;
    }
};

}

TEST_CASE("floors below the ground floor have levels below zero", "[basement]")
{
    Plan plan = makeEmptyPlan();
    Floor b2 = plan.floors[0];
    b2.id = "b2";
    b2.ceilingHeight = 2.4;
    b2.slabThickness = 0.25;
    Floor b1 = plan.floors[0];
    b1.id = "b1";
    b1.ceilingHeight = 2.5;
    b1.slabThickness = 0.2;
    Floor f1 = plan.floors[0];
    f1.ceilingHeight = 3.0;
    f1.slabThickness = 0.2;
    Floor f2 = plan.floors[0];
    f2.id = "f2";

    SECTION("one floor below ground")
    {
        plan.floors = {b1, f1, f2};
        const std::vector<double> lowestAtZero = floorElevations(plan);
        REQUIRE(lowestAtZero.size() == 3);
        CHECK(lowestAtZero[0] == Approx(0.0).margin(1e-12));
        CHECK(lowestAtZero[1] == Approx(2.7));
        CHECK(lowestAtZero[2] == Approx(5.9));

        plan.groundFloor = "f1";
        requirePlanValid(plan);
        CHECK(groundLevelFloor(plan).id == "f1");
        const std::vector<double> levels = floorElevations(plan);
        REQUIRE(levels.size() == 3);
        CHECK(levels[0] == Approx(-2.7));
        CHECK(levels[1] == Approx(0.0).margin(1e-12));
        CHECK(levels[2] == Approx(3.2));
    }
    SECTION("two floors below ground")
    {
        plan.floors = {b2, b1, f1, f2};
        plan.groundFloor = "f1";
        requirePlanValid(plan);
        const std::vector<double> levels = floorElevations(plan);
        REQUIRE(levels.size() == 4);
        CHECK(levels[0] == Approx(-2.65 - 2.7));
        CHECK(levels[1] == Approx(-2.7));
        CHECK(levels[2] == Approx(0.0).margin(1e-12));
        CHECK(levels[3] == Approx(3.2));
    }
    SECTION("the ground floor may be the lowest or the top floor")
    {
        plan.floors = {b1, f1};
        plan.groundFloor = "b1";
        const std::vector<double> lowest = floorElevations(plan);
        CHECK(lowest[0] == Approx(0.0).margin(1e-12));
        CHECK(lowest[1] == Approx(2.7));
        plan.groundFloor = "f1";
        const std::vector<double> levels = floorElevations(plan);
        CHECK(levels[0] == Approx(-2.7));
        CHECK(levels[1] == Approx(0.0).margin(1e-12));
    }
}

TEST_CASE("the build puts a basement below the ground", "[basement][build]")
{
    const Project project = basementProject();
    requirePlanValid(project.plan);
    const BuildPlan plan = makeBuildPlan(project, {});
    REQUIRE(plan.floors.size() == 2);
    CHECK(plan.floors[0].elevation == Approx(-2.8));
    CHECK(plan.floors[1].elevation == Approx(0.0).margin(1e-12));
    CHECK(plan.floors[0].slab.top == Approx(0.0).margin(1e-12));
    REQUIRE_FALSE(plan.floors[0].rooms.empty());
    CHECK(plan.floors[0].rooms[0].floorZ == Approx(-2.8));
    CHECK(buildProblemsWith(plan, "below_ground_no_walls").empty());
}

TEST_CASE("a floor below ground without walls is reported", "[basement][build]")
{
    Project project = basementProject();
    project.plan.floors[0].walls.clear();
    project.plan.floors[0].rooms.clear();
    project.plan.floors[0].points.clear();
    requirePlanValid(project.plan);
    const std::vector<BuildProblem> found = buildProblemsWith(makeBuildPlan(project, {}), "below_ground_no_walls");
    REQUIRE(found.size() == 1);
    CHECK(found[0].severity == BuildSeverity::Warning);
    CHECK(found[0].floor == "b1");
    CHECK(found[0].object.empty());
    CHECK(found[0].message == "Floor b1 is below ground level but has no walls, so nothing holds back the ground round it.");

    // The same floor at ground level is no basement.
    project.plan.groundFloor.reset();
    CHECK(buildProblemsWith(makeBuildPlan(project, {}), "below_ground_no_walls").empty());
}

TEST_CASE("the ground is cut round a sunken floor, its light well and its ramp", "[basement][site]")
{
    Project project = basementProject();
    project.plan.site.ground.enabled = true;
    project.plan.site.ground.margin = 2.0;

    SECTION("a basement under the house")
    {
        const std::optional<BuildPart> ground = sitePart(project, "Site_Ground");
        REQUIRE(ground.has_value());
        CHECK(faceArea(*ground) == Approx(8.2 * 8.2 - 4.2 * 4.2).margin(1e-4));
    }
    SECTION("earth faces down the cut meet the basement's outer wall faces and face into the cut")
    {
        const std::optional<BuildPart> ground = sitePart(project, "Site_Ground");
        REQUIRE(ground.has_value());
        std::size_t sides = 0;
        for (const PartFace& face : ground->faces) {
            if (face.outline.size() != 4 || face.outline[0].z == face.outline[2].z) continue;
            ++sides;
            CHECK(face.outline[2].z == Approx(0.0));
            CHECK(face.outline[0].z < -2.0);
            const Vec3& a = face.outline[0];
            const Vec3& b = face.outline[1];
            const double nx = b.y - a.y;
            const double ny = a.x - b.x;
            const double mx = 0.5 * (a.x + b.x) + 1e-3 * nx / std::hypot(nx, ny);
            const double my = 0.5 * (a.y + b.y) + 1e-3 * ny / std::hypot(nx, ny);
            CHECK(mx > -0.1);
            CHECK(mx < 4.1);
            CHECK(my > -4.1);
            CHECK(my < 0.1);
        }
        CHECK(sides == 4);
    }
    SECTION("a light well: an area the basement's walls close that is no room stays open")
    {
        project.plan.floors[0] = boxFloor("b1", "b", 0.0, 0.0, 8.0, 4.0, false, 2.6);
        requirePlanValid(project.plan);
        const std::vector<PlanArea> footprint = floorFootprint(project.plan.floors[0]);
        REQUIRE(footprint.size() == 1);
        REQUIRE(footprint[0].holes.size() == 1);
        const std::optional<BuildPart> ground = sitePart(project, "Site_Ground");
        REQUIRE(ground.has_value());
        // The cut is the basement's whole outline, from -0.1 to 8.1 across and 4.2 deep.
        CHECK(faceArea(*ground) == Approx(12.2 * 8.2 - 8.2 * 4.2).margin(1e-4));
    }
    SECTION("a ramp outside the basement up to the ground")
    {
        project.plan.floors[0].stairs.push_back(rampAt("s1", 7.0, -20.0));
        requirePlanValid(project.plan);
        const double length = 2.8 / kMaxRampSlope;
        const std::optional<BuildPart> ground = sitePart(project, "Site_Ground");
        REQUIRE(ground.has_value());
        // Bounds: x from -0.1 to 8.5 and y from -20 to 4.1, with 2 m round them.
        const double box = (8.6 + 4.0) * (24.1 + 4.0);
        CHECK(faceArea(*ground) == Approx(box - 4.2 * 4.2 - 3.0 * length).margin(1e-3));
    }
}

TEST_CASE("a ramp is one sloped solid at most kMaxRampSlope steep", "[basement][stairs]")
{
    const StairType* type = findStairType(kRampStairId);
    REQUIRE(type != nullptr);
    CHECK(type->name() == "Ramp");
    CHECK_FALSE(type->usesTurn());

    const Project project = basementProject();
    for (const double rotation : {0.0, 90.0, 215.0}) {
        INFO("rotation " << rotation);
        const Stair ramp = rampAt("s1", 1.0, 2.0, 2.5, rotation);
        const StairLayout layout = stairLayout(project.plan, project.plan.floors[0], ramp);
        requireOk(layout.status);
        CHECK(isRampLayout(layout));
        CHECK(layout.toFloor == "f1");
        CHECK(layout.rise == Approx(2.8));
        CHECK(layout.length == Approx(2.8 / kMaxRampSlope));
        CHECK(layout.rise / layout.length == Approx(kMaxRampSlope));
        REQUIRE(layout.steps.size() == 1);
        const StairStep& step = layout.steps[0];
        REQUIRE(step.outline.size() == 4);
        REQUIRE(step.slopedTop.size() == 4);
        CHECK(signedArea(step.outline) == Approx(2.5 * layout.length));
        CHECK(step.bottom == Approx(0.0));
        CHECK(step.top == Approx(2.8));
        CHECK(stairStepTopAt(step, {ramp.x, ramp.y}) == Approx(0.0).margin(1e-9));
        CHECK(stairStepTopAt(step, layout.arrival) == Approx(2.8));
        const Vec2 middle{(ramp.x + layout.arrival.x) / 2.0, (ramp.y + layout.arrival.y) / 2.0};
        CHECK(stairStepTopAt(step, middle) == Approx(1.4));
        // Each corner's height is where it lies along the climb.
        for (std::size_t i = 0; i < 4; ++i) {
            const double along = distance(step.outline[i], {ramp.x, ramp.y}) < 1.3 ? 0.0 : 2.8;
            CHECK(step.slopedTop[i] == Approx(along).margin(1e-9));
        }
    }

    Stair flat;
    flat.id = "s2";
    CHECK_FALSE(isRampLayout(stairLayout(project.plan, project.plan.floors[0], flat)));
}

TEST_CASE("a built ramp is closed and planar from the basement up to the ground", "[basement][stairs][build][schema]")
{
    Project project = basementProject();
    project.plan.floors[0].stairs.push_back(rampAt("s1", 7.0, -20.0, 3.0, 30.0));
    requirePlanValid(project.plan);
    const BuildPlan plan = makeBuildPlan(project, {});
    REQUIRE(plan.floors[0].stairs.size() == 1);
    const StairBuild& built = plan.floors[0].stairs[0];
    CHECK(built.type == "ramp");
    REQUIRE(built.steps.size() == 1);
    const StairStepBuild& step = built.steps[0];
    REQUIRE(step.slopedTop.size() == step.outline.size());
    CHECK(signedArea(step.outline) > 0.0);
    CHECK(step.bottom == Approx(-2.8));
    CHECK(*std::max_element(step.slopedTop.begin(), step.slopedTop.end()) == Approx(0.0).margin(1e-9));
    CHECK(*std::min_element(step.slopedTop.begin(), step.slopedTop.end()) == Approx(-2.8));

    const Solid solid = solidOf(step);
    CHECK(solid.points.size() == 6);
    CHECK(solid.faces.size() == 5);
    const double length = 2.8 / kMaxRampSlope;
    CHECK(requireClosedAndPlanar(solid) == Approx(3.0 * length * 2.8 / 2.0));

    // Collision is one hull of the wedge's six corners.
    const auto shape = std::find_if(plan.collision[0].begin(), plan.collision[0].end(), [](const CollisionShape& s) {
        return s.kind == CollisionTargetKind::Stair && s.id == "s1";
    });
    REQUIRE(shape != plan.collision[0].end());
    CHECK(shape->pieces.empty());
    REQUIRE(shape->hulls.size() == 1);
    CHECK(shape->hulls[0].size() == 6);

    // The job gives the sloped top with the outline.
    TempDir tmp("job-ramp");
    const Json job = makeBuildJob(project, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    const Json& jsonStep = job["params"]["floors"][0]["stairs"][0]["steps"][0];
    REQUIRE(jsonStep["sloped_top"].size() == step.outline.size());
    CHECK(jsonStep["sloped_top"][0].get<double>() == Approx(step.slopedTop[0]));
    CHECK(job["params"]["floors"][0]["stairs"][0]["steps"].size() == 1);
    const std::string problem = schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("a ramp's railing follows its slope", "[basement][stairs]")
{
    Project project = basementProject();
    project.plan.floors[0].stairs.push_back(rampAt("s1", 7.0, -20.0));
    const std::vector<double> levels = floorElevations(project.plan);
    const std::vector<StairRailing> railings = stairRailings(project.plan, TrimSettings{}, levels);
    const auto railing = std::find_if(railings.begin(), railings.end(), [](const StairRailing& r) { return r.kind == "railing"; });
    REQUIRE(railing != railings.end());
    REQUIRE_FALSE(railing->sweeps.empty());
    const std::vector<std::vector<Vec3>>& sections = railing->sweeps[0].sections;
    REQUIRE(sections.size() >= 2);
    const auto meanZ = [](const std::vector<Vec3>& section) {
        double z = 0.0;
        for (const Vec3& p : section) z += p.z;
        return z / static_cast<double>(section.size());
    };
    const double height = TrimSettings{}.railingHeight;
    // It climbs with the ramp until it would run along the guard round the ramp's opening at ground level, where it
    // stops and the guard carries on.
    CHECK(meanZ(sections.back()) > meanZ(sections.front()) + 1.0);
    CHECK(meanZ(sections.back()) <= height + 1e-6);
    CHECK(meanZ(sections.front()) == Approx(-2.8 + height).margin(0.2));
}

TEST_CASE("a ramp down to a basement may stand outside its walls", "[basement][stairs]")
{
    Project project = basementProject();
    project.plan.floors[0].stairs.push_back(rampAt("s1", 7.0, -20.0));
    const Plan& plan = project.plan;
    CHECK(stairProblemsWith(plan, plan.floors[0], "stair_outside_floor").empty());
    CHECK(stairProblemsWith(plan, plan.floors[0], "stair_arrival_outside_room").empty());
    CHECK(stairProblemsWith(plan, plan.floors[0], "ramp_too_long").empty());
    CHECK(stairProblemsWith(plan, plan.floors[0], "ramp_too_steep").empty());

    // With the basement at ground level the same ramp reaches outside a floor that has one above it.
    project.plan.groundFloor.reset();
    CHECK(stairProblemsWith(project.plan, project.plan.floors[0], "stair_outside_floor").size() == 1);
    CHECK(stairProblemsWith(project.plan, project.plan.floors[0], "stair_arrival_outside_room").size() == 1);
}

TEST_CASE("a ramp that is too long or too steep is reported", "[basement][stairs]")
{
    SECTION("too long")
    {
        Project project = basementProject();
        Stair ramp = rampAt("s1", 7.0, -40.0);
        ramp.rise = 5.0;
        project.plan.floors[1].stairs.push_back(ramp);
        const std::vector<StairProblem> found = stairProblemsWith(project.plan, project.plan.floors[1], "ramp_too_long");
        REQUIRE(found.size() == 1);
        CHECK_FALSE(found[0].error);
        CHECK(found[0].message == "Stair s1 is a ramp 33.3 m long, more than the 30.0 m a ramp should be. Lower its rise.");
        project.plan.floors[1].stairs[0].rise = 0.9;
        CHECK(stairProblemsWith(project.plan, project.plan.floors[1], "ramp_too_long").empty());
    }
    SECTION("too steep")
    {
        static const bool registered = registerStairType(std::make_unique<SteepRamp>());
        (void)registered;
        REQUIRE(findStairType("test_steep_ramp") != nullptr);
        Project project = basementProject();
        Stair steep = rampAt("s1", 7.0, -10.0);
        steep.type = "test_steep_ramp";
        project.plan.floors[0].stairs.push_back(steep);
        const std::vector<StairProblem> found = stairProblemsWith(project.plan, project.plan.floors[0], "ramp_too_steep");
        REQUIRE(found.size() == 1);
        CHECK(found[0].error);
        CHECK(found[0].message == "Stair s1 is a ramp steeper than 15 percent, so it is not built.");
        const BuildPlan plan = makeBuildPlan(project, {});
        CHECK(plan.floors[0].stairs.empty());
        CHECK(buildProblemsWith(plan, "ramp_too_steep").size() == 1);
    }
}

TEST_CASE("SetGroundFloorCommand sets and clears the ground floor with undo", "[basement][commands]")
{
    Project project = basementProject();
    project.plan.groundFloor.reset();
    const Project before = project;

    SetGroundFloorCommand set(Id("f1"));
    CHECK(set.name() == "Set ground floor");
    CHECK(set.changes() == Change::Floors);
    requireOk(set.apply(project));
    requirePlanValid(project.plan);
    CHECK(project.plan.groundFloor == std::optional<Id>("f1"));
    CHECK(floorElevations(project.plan)[0] == Approx(-2.8));
    set.undo(project);
    CHECK(project.plan == before.plan);
    requireOk(set.apply(project));
    CHECK(project.plan.groundFloor == std::optional<Id>("f1"));

    SetGroundFloorCommand clear(std::nullopt);
    requireOk(clear.apply(project));
    CHECK_FALSE(project.plan.groundFloor.has_value());
    CHECK(floorElevations(project.plan)[0] == Approx(0.0).margin(1e-12));
    clear.undo(project);
    CHECK(project.plan.groundFloor == std::optional<Id>("f1"));

    const Project unchanged = project;
    SetGroundFloorCommand unknown(Id("f9"));
    const Status refused = unknown.apply(project);
    CHECK(refused.code == ErrorCode::NotFound);
    CHECK(refused.message == "There is no floor f9.");
    CHECK(project.plan == unchanged.plan);
}

TEST_CASE("AddStairCommand adds a ramp down to a basement with undo", "[basement][commands]")
{
    Project project = basementProject();
    const Project before = project;
    AddStairCommand add("b1", rampAt("", 7.0, -20.0));
    requireOk(add.apply(project));
    requirePlanValid(project.plan);
    REQUIRE(project.plan.floors[0].stairs.size() == 1);
    const Id id = add.newStairId();
    CHECK(project.plan.floors[0].stairs[0].id == id);
    CHECK(project.plan.floors[0].stairs[0].type == "ramp");
    add.undo(project);
    CHECK(project.plan == before.plan);
    requireOk(add.apply(project));
    CHECK(project.plan.floors[0].stairs[0].id == id);
}

TEST_CASE("removing the ground floor clears ground_floor and undo brings it back", "[basement][commands]")
{
    Project project = basementProject();
    project.plan.floors.push_back(boxFloor("f2", "u", 0.0, 0.0, 4.0, 4.0, true));
    requirePlanValid(project.plan);

    SECTION("the ground floor")
    {
        const Project before = project;
        RemoveFloorCommand remove("f1");
        requireOk(remove.apply(project));
        CHECK_FALSE(project.plan.groundFloor.has_value());
        requirePlanValid(project.plan);
        CHECK(floorElevations(project.plan)[0] == Approx(0.0).margin(1e-12));
        remove.undo(project);
        CHECK(project.plan == before.plan);
        requireOk(remove.apply(project));
        CHECK_FALSE(project.plan.groundFloor.has_value());
    }
    SECTION("another floor keeps it")
    {
        const Project before = project;
        RemoveFloorCommand remove("f2");
        requireOk(remove.apply(project));
        CHECK(project.plan.groundFloor == std::optional<Id>("f1"));
        requirePlanValid(project.plan);
        remove.undo(project);
        CHECK(project.plan == before.plan);
    }
    SECTION("the basement under it")
    {
        RemoveFloorCommand remove("b1");
        requireOk(remove.apply(project));
        CHECK(project.plan.groundFloor == std::optional<Id>("f1"));
        CHECK(floorElevations(project.plan)[0] == Approx(0.0).margin(1e-12));
    }
}

TEST_CASE("rampSlope gives a ramp's rise over its length and nothing for steps", "[basement][stairs]")
{
    const Project project = basementProject();
    const StairLayout ramp = stairLayout(project.plan, project.plan.floors[0], rampAt("s1", 7.0, -20.0));
    const std::optional<double> slope = rampSlope(ramp);
    REQUIRE(slope.has_value());
    CHECK(*slope == Approx(kMaxRampSlope));
    CHECK(*slope == Approx(ramp.rise / ramp.length));

    Stair steps;
    steps.id = "s2";
    CHECK_FALSE(rampSlope(stairLayout(project.plan, project.plan.floors[0], steps)).has_value());
    CHECK_FALSE(rampSlope(StairLayout{}).has_value());
}

TEST_CASE("floorProblems reports a floor below ground without walls, as the build does", "[basement][build]")
{
    Project project = basementProject();
    CHECK(floorProblems(project.plan, project.plan.floors[0]).empty());
    project.plan.floors[0].walls.clear();
    project.plan.floors[0].rooms.clear();
    project.plan.floors[0].points.clear();
    const std::vector<BuildProblem> found = floorProblems(project.plan, project.plan.floors[0]);
    REQUIRE(found.size() == 1);
    CHECK(found[0].code == "below_ground_no_walls");
    CHECK(found[0].severity == BuildSeverity::Warning);
    CHECK(found[0].floor == "b1");
    CHECK(found[0].step == kCheckStep);
    CHECK(found == buildProblemsWith(makeBuildPlan(project, {}), "below_ground_no_walls"));

    // The ground floor itself and a basement that is the lowest floor at ground level have none.
    CHECK(floorProblems(project.plan, project.plan.floors[1]).empty());
    project.plan.groundFloor.reset();
    CHECK(floorProblems(project.plan, project.plan.floors[0]).empty());
}

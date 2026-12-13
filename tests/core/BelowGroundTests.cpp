#include "TestSupport.h"

#include <plynth/core/BelowGround.h>
#include <plynth/core/BuildGeometry.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/BuildProblem.h>
#include <plynth/core/Collision.h>
#include <plynth/core/Plan.h>
#include <plynth/core/StairCores.h>
#include <plynth/core/Stairs.h>
#include <plynth/core/Storeys.h>
#include <plynth/core/commands/LightWellCommands.h>
#include <plynth/core/commands/StairCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using Catch::Approx;

namespace {

// A floor with a closed rectangle of walls 0.2 thick from (x0, y0) to (x1, y1) and a room inside.
Floor boxFloor(const std::string& id, const std::string& prefix, double x0, double y0, double x1, double y1, double ceiling = 3.0)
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
    Room r;
    r.id = prefix + "r1";
    r.walls = {prefix + "w1", prefix + "w2", prefix + "w3", prefix + "w4"};
    f.rooms.push_back(r);
    return f;
}

// A basement b1 (ceiling 2.6, so a rise of 2.8) under a ground floor f1, both 6 m squares.
Project basementProject()
{
    Project project = makeNewProject();
    project.plan.floors = {boxFloor("b1", "b", 0.0, 0.0, 6.0, 6.0, 2.6), boxFloor("f1", "g", 0.0, 0.0, 6.0, 6.0)};
    project.plan.groundFloor = "f1";
    return project;
}

// A straight stair on the ground floor that goes down, climbing from the basement toward +y.
Stair downStair()
{
    Stair s;
    s.id = "s1";
    s.x = 3.0;
    s.y = 1.0;
    s.width = 1.0;
    s.down = true;
    return s;
}

// A light well beside the basement, to the north of its walls.
LightWell wellNorth()
{
    LightWell w;
    w.outline = {{1.0, -2.25}, {3.0, -2.25}, {3.0, -0.25}, {1.0, -0.25}};
    w.wallThickness = 0.1;
    return w;
}

// An outline that crosses itself and still has an area.
std::vector<PlanXY> bowTie()
{
    return {{0.0, 0.0}, {2.0, 2.0}, {4.0, 0.0}, {0.0, 3.0}};
}

// The build problems with this code.
std::vector<BuildProblem> problemsWith(const BuildPlan& plan, const std::string& code)
{
    std::vector<BuildProblem> out;
    for (const BuildProblem& p : plan.problems) {
        if (p.code == code) out.push_back(p);
    }
    return out;
}

// The part with this plynth_id among the parts of a floor.
const BuildPart* partOf(const BuildPlan& plan, std::size_t floorIndex, const std::string& id)
{
    if (floorIndex >= plan.floorParts.size()) return nullptr;
    for (const BuildPart& part : plan.floorParts[floorIndex]) {
        if (part.id == id) return &part;
    }
    return nullptr;
}

// The part the site maker makes with this object name.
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

}

TEST_CASE("light well values are checked", "[belowground]")
{
    const Plan plan = makeEmptyPlan();
    LightWell well = wellNorth();
    CHECK(checkLightWellValues(well, "/w").ok());
    CHECK(checkLightWell(well, plan, plan.floors[0]).ok());

    SECTION("the outline needs three points and an area")
    {
        well.outline = {{0.0, 0.0}, {1.0, 0.0}};
        CHECK_FALSE(checkLightWellValues(well, "/w").ok());
        well.outline = {{0.0, 0.0}, {1.0, 0.0}, {2.0, 0.0}};
        const Status flat = checkLightWellValues(well, "/w");
        CHECK_FALSE(flat.ok());
        CHECK(flat.where == "/w/outline");
    }
    SECTION("the depth and the wall thickness have ranges")
    {
        well.depth = 0.1;
        CHECK_FALSE(checkLightWellValues(well, "/w").ok());
        well.depth = 31.0;
        CHECK_FALSE(checkLightWellValues(well, "/w").ok());
        well.depth = 2.0;
        CHECK(checkLightWellValues(well, "/w").ok());
        well.wallThickness = 0.01;
        const Status thin = checkLightWellValues(well, "/w");
        CHECK_FALSE(thin.ok());
        CHECK(thin.where == "/w/wall_thickness");
        well.wallThickness = 2.0;
        CHECK_FALSE(checkLightWellValues(well, "/w").ok());
    }
    SECTION("a crossing outline is refused by checkLightWell")
    {
        well.outline = bowTie();
        CHECK(checkLightWellValues(well, "/w").ok());
        CHECK_FALSE(checkLightWell(well, plan, plan.floors[0]).ok());
    }
    SECTION("the material must be a well formed name")
    {
        well.material = "bad name";
        const Status bad = checkLightWellValues(well, "/w");
        CHECK_FALSE(bad.ok());
        CHECK(bad.where == "/w/material");
    }
}

TEST_CASE("light well commands add, change and undo", "[belowground][commands]")
{
    Project project = basementProject();
    const Project before = project;

    AddLightWellCommand add("b1", wellNorth());
    requireOk(add.apply(project));
    const Id id = add.newLightWellId();
    CHECK(id == "lw1");
    REQUIRE(project.plan.floors[0].lightWells.size() == 1);
    CHECK(project.plan.floors[0].lightWells[0].id == id);
    requirePlanValid(project.plan);

    LightWell values = wellNorth();
    values.depth = 2.0;
    values.grating = true;
    SetLightWellCommand set(id, values);
    const Project added = project;
    requireOk(set.apply(project));
    CHECK(project.plan.floors[0].lightWells[0].grating);
    CHECK(project.plan.floors[0].lightWells[0].id == id);
    set.undo(project);
    CHECK(project.plan == added.plan);

    add.undo(project);
    CHECK(project.plan == before.plan);
    requireOk(add.apply(project));
    CHECK(project.plan.floors[0].lightWells[0].id == id);

    LightWell crossing;
    crossing.outline = bowTie();
    AddLightWellCommand refused("b1", crossing);
    CHECK_FALSE(refused.apply(project).ok());
    AddLightWellCommand noFloor("f9", wellNorth());
    CHECK(noFloor.apply(project).code == ErrorCode::NotFound);
    SetLightWellCommand noWell("lw9", wellNorth());
    CHECK(noWell.apply(project).code == ErrorCode::NotFound);
}

TEST_CASE("a light well beside a basement is built with a pit floor, walls and a cut in the ground", "[belowground][build]")
{
    Project project = basementProject();
    project.plan.site.ground.enabled = true;
    project.plan.site.ground.margin = 2.0;
    LightWell well = wellNorth();
    well.id = "lw1";
    project.plan.floors[0].lightWells.push_back(well);
    requirePlanValid(project.plan);

    const BuildPlan plan = makeBuildPlan(project, {});
    const BuildPart* part = partOf(plan, 0, "lw1");
    REQUIRE(part != nullptr);
    CHECK(part->kind == "light_well");
    CHECK(part->object == "b1_lw1_LightWell");
    CHECK(problemsWith(plan, "light_well_not_below_ground").empty());

    // The basement's level is -2.8: the pit slab is 0.15 under it and the walls reach ground level.
    REQUIRE(part->prisms.size() == 2);
    CHECK(part->prisms[0].bottom == Approx(-2.8 - kLightWellFloorThickness));
    CHECK(part->prisms[0].top == Approx(-2.8));
    CHECK(part->prisms[1].bottom == Approx(-2.8 - kLightWellFloorThickness));
    CHECK(part->prisms[1].top == Approx(0.0).margin(1e-12));
    CHECK_FALSE(part->prisms[1].holes.empty());
    REQUIRE_FALSE(part->collision.empty());
    double lowest = 0.0;
    for (const CollisionPiece& piece : part->collision) lowest = std::min(lowest, piece.bottom);
    CHECK(lowest == Approx(-2.8 - kLightWellFloorThickness));

    // The ground is cut as far as the walls reach: the outline grown by 0.1, so x from 0.9 to 3.1 and y from
    // -2.35 to -0.15. The bounds are x from -0.1 to 6.1 and y from -2.35 to 6.1, with 2 m round them.
    const std::optional<BuildPart> ground = sitePart(project, "Site_Ground");
    REQUIRE(ground.has_value());
    const double box = (6.2 + 4.0) * (8.45 + 4.0);
    CHECK(faceArea(*ground) == Approx(box - 6.2 * 6.2 - 2.2 * 2.2).margin(1e-3));
}

TEST_CASE("a light well can be shallower than the floor and have a grating", "[belowground][build]")
{
    Project project = basementProject();
    LightWell well = wellNorth();
    well.id = "lw1";
    well.depth = 1.5;
    well.grating = true;
    project.plan.floors[0].lightWells.push_back(well);

    const BuildPlan plan = makeBuildPlan(project, {});
    const BuildPart* part = partOf(plan, 0, "lw1");
    REQUIRE(part != nullptr);
    CHECK(part->prisms[0].top == Approx(-1.5));
    CHECK(part->prisms[0].bottom == Approx(-1.5 - kLightWellFloorThickness));
    // Two prisms for the slab and the walls, then one for each bar.
    REQUIRE(part->prisms.size() > 20);
    for (std::size_t i = 2; i < part->prisms.size(); ++i) {
        CHECK(part->prisms[i].top == Approx(0.0).margin(1e-12));
        CHECK(part->prisms[i].bottom < 0.0);
    }
    const bool walkable = std::any_of(part->collision.begin(), part->collision.end(),
                                      [](const CollisionPiece& c) { return c.top == 0.0 && c.bottom > -0.1; });
    CHECK(walkable);
}

TEST_CASE("a light well that is not below ground or has a bad outline is left out", "[belowground][build]")
{
    Project project = basementProject();
    LightWell up = wellNorth();
    up.id = "lw1";
    project.plan.floors[1].lightWells.push_back(up);
    LightWell crossing;
    crossing.id = "lw2";
    crossing.outline = bowTie();
    project.plan.floors[0].lightWells.push_back(crossing);

    const BuildPlan plan = makeBuildPlan(project, {});
    const std::vector<BuildProblem> notBelow = problemsWith(plan, "light_well_not_below_ground");
    REQUIRE(notBelow.size() == 1);
    CHECK(notBelow[0].severity == BuildSeverity::Warning);
    CHECK(notBelow[0].object == "lw1");
    CHECK(notBelow[0].floor == "f1");
    const std::vector<BuildProblem> invalid = problemsWith(plan, "light_well_outline_invalid");
    REQUIRE(invalid.size() == 1);
    CHECK(invalid[0].severity == BuildSeverity::Error);
    CHECK(invalid[0].object == "lw2");
    CHECK(partOf(plan, 0, "lw2") == nullptr);
    CHECK(partOf(plan, 1, "lw1") == nullptr);
    CHECK(builtLightWells(project.plan, project.plan.floors[0]).empty());
}

TEST_CASE("an opening against the earth below ground is reported unless a light well is in front of it", "[belowground][build]")
{
    Project project = basementProject();
    Opening window;
    window.id = "o1";
    window.wall = "bw1";
    window.offset = 2.0;
    window.type = OpeningType::Window;
    window.width = 1.0;
    window.height = 1.0;
    window.sill = 1.0;
    project.plan.floors[0].openings.push_back(window);

    const std::vector<BuildProblem> found = floorProblems(project.plan, project.plan.floors[0]);
    REQUIRE(found.size() == 1);
    CHECK(found[0].code == "opening_below_ground");
    CHECK(found[0].severity == BuildSeverity::Warning);
    CHECK(found[0].object == "o1");
    CHECK(found[0].floor == "b1");
    CHECK(problemsWith(makeBuildPlan(project, {}), "opening_below_ground").size() == 1);

    SECTION("a light well in front of the window opens it onto air")
    {
        LightWell well = wellNorth();
        well.id = "lw1";
        project.plan.floors[0].lightWells.push_back(well);
        CHECK(floorProblems(project.plan, project.plan.floors[0]).empty());
    }
    SECTION("the same window on the ground floor is not reported")
    {
        project.plan.floors[0].openings.clear();
        window.wall = "gw1";
        project.plan.floors[1].openings.push_back(window);
        CHECK(floorProblems(project.plan, project.plan.floors[1]).empty());
    }
    SECTION("with no ground floor chosen nothing is below ground")
    {
        project.plan.groundFloor.reset();
        CHECK(floorProblems(project.plan, project.plan.floors[0]).empty());
    }
}

TEST_CASE("a plan with no light wells and no down stairs builds as before", "[belowground][build]")
{
    const Project project = basementProject();
    const BuildPlan plan = makeBuildPlan(project, {});
    CHECK_FALSE(hasStairFlights(project.plan));
    for (const std::vector<BuildPart>& parts : plan.floorParts) {
        for (const BuildPart& part : parts) CHECK(part.kind != "light_well");
    }
    for (const char* code : {"light_well_not_below_ground", "light_well_outline_invalid", "opening_below_ground", "stair_down_no_floor"}) {
        CHECK(problemsWith(plan, code).empty());
    }
}

TEST_CASE("a stair marked down stands on the floor below and climbs to its own floor", "[belowground][stair]")
{
    Project project = basementProject();
    project.plan.floors[1].stairs.push_back(downStair());
    requirePlanValid(project.plan);
    const Floor& basement = project.plan.floors[0];
    const Floor& ground = project.plan.floors[1];

    const StairLayout layout = stairLayout(project.plan, ground, ground.stairs[0]);
    REQUIRE(layout.status.ok());
    CHECK(layout.fromFloor == "b1");
    CHECK(layout.toFloor == "f1");
    CHECK(layout.rise == Approx(2.8));
    CHECK(layout.riserCount == 15);

    CHECK(hasStairFlights(project.plan));
    CHECK(stairsOnFloor(project.plan, basement).size() == 1);
    CHECK(stairsOnFloor(project.plan, ground).empty());
    CHECK(stairDownTarget(project.plan, ground, ground.stairs[0]) == &basement);

    const Plan flat = withStairFlights(project.plan);
    REQUIRE(flat.floors[0].stairs.size() == 1);
    CHECK(flat.floors[0].stairs[0].id == "s1");
    CHECK_FALSE(flat.floors[0].stairs[0].down);
    CHECK(flat.floors[1].stairs.empty());

    for (const StairProblem& problem : stairProblems(project.plan, ground)) CHECK_FALSE(problem.error);
}

TEST_CASE("a down stair builds the same as the stair marked on the floor below", "[belowground][stair][build]")
{
    Project down = basementProject();
    down.plan.floors[1].stairs.push_back(downStair());

    Project up = basementProject();
    Stair s = downStair();
    s.down = false;
    up.plan.floors[0].stairs.push_back(s);

    const BuildPlan downPlan = makeBuildPlan(down, {});
    const BuildPlan upPlan = makeBuildPlan(up, {});
    REQUIRE(downPlan.floors.size() == 2);
    REQUIRE(downPlan.floors[0].stairs.size() == 1);
    CHECK(downPlan.floors[0].stairs[0].toFloor == "f1");
    CHECK(downPlan.floors[0].stairs[0].rise == Approx(2.8));
    CHECK_FALSE(downPlan.floors[0].stairs[0].hole.outline.empty());
    CHECK(downPlan.floors[1].stairs.empty());
    CHECK(downPlan.floors == upPlan.floors);
    CHECK(problemsWith(downPlan, "stair_down_no_floor").empty());
}

TEST_CASE("a down stair with no floor below is an error and is not built", "[belowground][stair][build]")
{
    Project project = basementProject();
    const Stair s = downStair();
    project.plan.floors[0].stairs.push_back(s);
    requirePlanValid(project.plan);

    const std::vector<StairProblem> found = stairProblems(project.plan, project.plan.floors[0]);
    CHECK(std::any_of(found.begin(), found.end(), [](const StairProblem& p) { return p.code == "stair_down_no_floor" && p.error; }));
    CHECK(stairDownTarget(project.plan, project.plan.floors[0], s) == nullptr);

    const BuildPlan plan = makeBuildPlan(project, {});
    const std::vector<BuildProblem> problems = problemsWith(plan, "stair_down_no_floor");
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].severity == BuildSeverity::Error);
    CHECK(problems[0].floor == "b1");
    CHECK(problems[0].object == "s1");
    CHECK(plan.floors[0].stairs.empty());
    CHECK(plan.floors[1].stairs.empty());

    AddStairCommand refused("b1", downStair());
    const Status status = refused.apply(project);
    CHECK(status.code == ErrorCode::InvalidValue);
    CHECK(status.message == "Add a floor below before placing a stair that goes down.");
}

TEST_CASE("down cannot be combined with rise or to_floor", "[belowground][stair]")
{
    Stair s = downStair();
    CHECK(checkStair(s).ok());
    s.rise = 1.0;
    CHECK(checkStair(s).code == ErrorCode::InvalidValue);
    s.rise.reset();
    s.toFloor = "f1";
    CHECK(checkStair(s).code == ErrorCode::InvalidValue);

    Project project = basementProject();
    Stair withRise = downStair();
    withRise.rise = 1.0;
    AddStairCommand add("f1", withRise);
    CHECK_FALSE(add.apply(project).ok());
}

TEST_CASE("AddStairCommand adds a down stair with undo", "[belowground][stair][commands]")
{
    Project project = basementProject();
    const Project before = project;
    AddStairCommand add("f1", downStair());
    requireOk(add.apply(project));
    requirePlanValid(project.plan);
    REQUIRE(project.plan.floors[1].stairs.size() == 1);
    CHECK(project.plan.floors[1].stairs[0].down);
    add.undo(project);
    CHECK(project.plan == before.plan);
}

TEST_CASE("a stair core from the basement up shafts the slab and builds its walls below ground", "[belowground][stair]")
{
    Project project = basementProject();
    StairCore core;
    core.id = "sc1";
    core.outline = rectangleOutline(1.0, 1.0, 2.0, 4.0);
    core.fromFloor = "b1";
    core.toFloor = "f1";
    project.plan.stairCores.push_back(core);
    requirePlanValid(project.plan);

    CHECK(stairCoreShafts(project.plan, 0).size() == 1);
    CHECK(stairCoreShafts(project.plan, 1).empty());
    const Project built = withStairCores(project);
    CHECK(findWall(built.plan.floors[0], "sc1_b1_w0") != nullptr);
    CHECK(findWall(built.plan.floors[1], "sc1_f1_w0") != nullptr);

    const BuildPlan plan = makeBuildPlan(project, {});
    REQUIRE(plan.floors.size() == 2);
    CHECK(plan.floors[0].elevation == Approx(-2.8));
    CHECK_FALSE(plan.floors[0].wallSolids.empty());
    CHECK(plan.floors[0].slab.top == Approx(0.0).margin(1e-12));
    CHECK_FALSE(plan.floors[0].slab.polygons.empty());
    for (const BuildProblem& problem : plan.problems) CHECK(problem.code.rfind("stair_core_", 0) != 0);
}

TEST_CASE("a down stair inside a stair core from the basement builds without errors", "[belowground][stair][build]")
{
    Project project = basementProject();
    StairCore core;
    core.id = "sc1";
    core.outline = rectangleOutline(1.0, 0.5, 4.0, 5.0);
    core.fromFloor = "b1";
    core.toFloor = "f1";
    project.plan.stairCores.push_back(core);
    project.plan.floors[1].stairs.push_back(downStair());
    requirePlanValid(project.plan);

    const BuildPlan plan = makeBuildPlan(project, {});
    REQUIRE(plan.floors[0].stairs.size() == 1);
    for (const BuildProblem& problem : plan.problems) {
        CHECK((problem.code.rfind("stair_", 0) != 0 || problem.severity != BuildSeverity::Error));
    }
}

TEST_CASE("the floors below ground are built at negative levels with collision there", "[belowground][build]")
{
    const Project project = basementProject();
    const BuildPlan plan = makeBuildPlan(project, {});
    REQUIRE(plan.floors.size() == 2);
    CHECK(plan.floors[0].elevation == Approx(-2.8));
    CHECK(plan.floors[0].slab.bottom == Approx(-0.2));
    CHECK(plan.floors[0].slab.top == Approx(0.0).margin(1e-12));
    const std::vector<CollisionShape> shapes = floorCollision(project.plan.floors[0], plan.floors[0]);
    REQUIRE_FALSE(shapes.empty());
    bool below = false;
    for (const CollisionShape& shape : shapes) {
        for (const CollisionPiece& piece : shape.pieces) {
            CHECK(piece.top <= 1e-9);
            below = below || piece.bottom < -2.0;
        }
    }
    CHECK(below);
}

namespace {

// The plan area of a part's prisms that are its slab (they top out well below ground) or its walls, holes taken off.
double prismArea(const BuildPart& part, bool slab)
{
    double area = 0.0;
    for (const PartPrism& prism : part.prisms) {
        if ((prism.top < -0.5) != slab) continue;
        double size = std::fabs(signedArea(prism.outline));
        for (const auto& hole : prism.holes) size -= std::fabs(signedArea(hole));
        area += size;
    }
    return area;
}

}

TEST_CASE("a light well against the house leaves its slab and walls out of the house's footprint", "[core][roof246][belowground]")
{
    Project project = basementProject();
    LightWell well;
    well.id = "lw1";
    // The house's outer wall face is at plan y = -0.1. The well's outline reaches into the house up to y = 0.5.
    well.outline = {{1.0, -2.25}, {3.0, -2.25}, {3.0, 0.5}, {1.0, 0.5}};
    well.wallThickness = 0.1;
    project.plan.floors[0].lightWells.push_back(well);

    const BuildPlan plan = makeBuildPlan(project, {});
    const BuildPart* part = partOf(plan, 0, "lw1");
    REQUIRE(part != nullptr);
    // The pit is 2 m wide; 2.15 m of its length lies outside the house.
    CHECK(prismArea(*part, true) == Approx(2.0 * 2.15).margin(1e-6));
    // The retaining wall is the ring round the outline, 0.1 m thick, less what the house fills.
    CHECK(prismArea(*part, false) == Approx(2.2 * 2.25 - 2.0 * 2.15).margin(1e-6));
    // Plan y runs the other way in the world: the house stands from world y 0.1 down to -6.1.
    for (const PartPrism& prism : part->prisms) {
        for (const Vec2& p : prism.outline) CHECK(p.y >= 0.1 - 1e-6);
    }
}

TEST_CASE("a light well beside the house keeps its whole slab and wall ring", "[core][roof246][belowground]")
{
    Project project = basementProject();
    LightWell well = wellNorth();
    well.id = "lw1";
    project.plan.floors[0].lightWells.push_back(well);
    const BuildPlan plan = makeBuildPlan(project, {});
    const BuildPart* part = partOf(plan, 0, "lw1");
    REQUIRE(part != nullptr);
    CHECK(prismArea(*part, true) == Approx(2.0 * 2.0).margin(1e-6));
    CHECK(prismArea(*part, false) == Approx(2.2 * 2.2 - 2.0 * 2.0).margin(1e-6));
}

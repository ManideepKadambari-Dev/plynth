#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/Canopies.h>
#include <plynth/core/Collision.h>
#include <plynth/core/Columns.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/commands/ColumnCommands.h>
#include <plynth/core/commands/DeleteCommands.h>
#include <plynth/core/commands/OpeningCommands.h>
#include <plynth/core/commands/WallCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// A column at a place with the defaults.
Column columnAt(double x, double y)
{
    Column c;
    c.x = x;
    c.y = y;
    return c;
}

// The square project with one column added by a command, and its id.
Project projectWithColumn(const Column& column, Id& id)
{
    Project p = test::squareProjectWithWalls();
    AddColumnCommand add("f1", column);
    test::requireOk(add.apply(p));
    id = add.newColumnId();
    return p;
}

// The part of the first floor with an id and a kind. Null when there is none.
const BuildPart* partOf(const BuildPlan& plan, const Id& id, const std::string& kind)
{
    for (const BuildPart& part : plan.floorParts.at(0)) {
        if (part.id == id && part.kind == kind) return &part;
    }
    return nullptr;
}

// Whether the build plan lists a problem with this code about an object.
bool hasProblem(const BuildPlan& plan, const std::string& code, const Id& object)
{
    return std::any_of(plan.problems.begin(), plan.problems.end(),
                       [&](const BuildProblem& p) { return p.code == code && p.object == object; });
}

// The area of the wall solids of the first floor, outlines less holes.
double solidArea(const BuildPlan& plan)
{
    double total = 0.0;
    for (const WallSolid& solid : plan.floors.at(0).wallSolids) {
        const auto area = [](const WallRing& ring) {
            double twice = 0.0;
            for (std::size_t i = 0; i < ring.points.size(); ++i) {
                const Vec2& a = ring.points[i];
                const Vec2& b = ring.points[(i + 1) % ring.points.size()];
                twice += a.x * b.y - b.x * a.y;
            }
            return twice / 2.0;
        };
        total += area(solid.outline);
        for (const WallRing& hole : solid.holes) total += area(hole);
    }
    return total;
}

}

TEST_CASE("the Column contract accepts a default object", "[core][columns]")
{
    CHECK(checkColumnValues(Column{}, "/test").ok());
}

TEST_CASE("the built-in column shapes are registered in order", "[core][columns]")
{
    const std::vector<const ColumnShape*> shapes = allColumnShapes();
    REQUIRE(shapes.size() >= 4);
    CHECK(shapes[0]->id() == "round");
    CHECK(shapes[1]->id() == "square");
    CHECK(shapes[2]->id() == "tapered");
    CHECK(shapes[3]->id() == "octagon");
    CHECK(findColumnShape("round") != nullptr);
    CHECK(findColumnShape("spiral") == nullptr);
}

TEST_CASE("every shape gives the same number of anticlockwise points at every height", "[core][columns]")
{
    for (const ColumnShape* shape : allColumnShapes()) {
        const std::vector<Vec2> foot = shape->section(0.4, 0.3, 0.0);
        const std::vector<Vec2> top = shape->section(0.4, 0.3, 1.0);
        CHECK(foot.size() == top.size());
        CHECK(foot.size() >= 4);
        double twice = 0.0;
        for (std::size_t i = 0; i < foot.size(); ++i) {
            const Vec2& a = foot[i];
            const Vec2& b = foot[(i + 1) % foot.size()];
            twice += a.x * b.y - b.x * a.y;
        }
        CHECK(twice > 0.0);
    }
}

TEST_CASE("shape sections have the width asked for", "[core][columns]")
{
    const auto spread = [](const std::vector<Vec2>& ring, bool inX) {
        double low = 1e300;
        double high = -1e300;
        for (const Vec2& p : ring) {
            low = std::min(low, inX ? p.x : p.y);
            high = std::max(high, inX ? p.x : p.y);
        }
        return high - low;
    };
    for (const char* id : {"round", "square", "octagon"}) {
        const ColumnShape* shape = findColumnShape(id);
        REQUIRE(shape);
        const std::vector<Vec2> ring = shape->section(0.5, 0.5, 0.0);
        CHECK(spread(ring, true) == Approx(0.5).margin(1e-6));
        CHECK(spread(ring, false) == Approx(0.5).margin(1e-6));
    }
    const ColumnShape* tapered = findColumnShape("tapered");
    REQUIRE(tapered);
    CHECK(tapered->defaultTopWidth(0.4) == Approx(0.3));
    CHECK(spread(tapered->section(0.4, 0.2, 1.0), true) == Approx(0.2).margin(1e-6));
    CHECK(spread(tapered->section(0.4, 0.2, 0.5), true) == Approx(0.3).margin(1e-6));
    CHECK(findColumnShape("round")->defaultTopWidth(0.4) == Approx(0.4));
}

TEST_CASE("column values are checked", "[core][columns]")
{
    const auto refused = [](auto change) {
        Column c = columnAt(1.0, 1.0);
        change(c);
        return checkColumnValues(c, "/c").code == ErrorCode::InvalidValue;
    };
    CHECK(refused([](Column& c) { c.shape = "spiral"; }));
    CHECK(refused([](Column& c) { c.width = 0.01; }));
    CHECK(refused([](Column& c) { c.width = 3.0; }));
    CHECK(refused([](Column& c) { c.topWidth = 0.0; }));
    CHECK(refused([](Column& c) { c.height = 0.0; }));
    CHECK(refused([](Column& c) { c.height = 50.0; }));
    CHECK(refused([](Column& c) { c.base = -0.1; }));
    CHECK(refused([](Column& c) { c.capital = 3.0; }));
    CHECK(refused([](Column& c) { c.height = 1.0; c.base = 0.6; c.capital = 0.6; }));
    CHECK(refused([](Column& c) { c.material = "bad name!"; }));
    CHECK(refused([](Column& c) { c.x = std::nan(""); }));
    CHECK(refused([](Column& c) { c.rotation = std::nan(""); }));

    Column fine = columnAt(0.0, 0.0);
    fine.shape = "tapered";
    fine.topWidth = 0.2;
    fine.height = 3.0;
    fine.base = 0.2;
    fine.capital = 0.2;
    fine.material = "oak_planks";
    CHECK(checkColumnValues(fine, "/c").ok());

    const Floor floor = test::squareFloorWithWalls();
    Column tall = columnAt(1.0, 1.0);
    tall.base = floor.ceilingHeight;
    CHECK(checkColumn(tall, floor).code == ErrorCode::InvalidValue);
    CHECK(checkColumn(columnAt(1.0, 1.0), floor).ok());
}

TEST_CASE("open wall values are checked", "[core][openwall]")
{
    Wall wall;
    wall.kind = WallKind::Open;
    wall.beam = 0.3;
    CHECK(checkOpenWallValues(wall, "/w").ok());
    wall.beam = 0.0;
    CHECK(checkOpenWallValues(wall, "/w").code == ErrorCode::InvalidValue);
    wall.beam = 3.0;
    CHECK(checkOpenWallValues(wall, "/w").code == ErrorCode::InvalidValue);
    wall.kind = WallKind::Solid;
    wall.beam = 0.3;
    CHECK(checkOpenWallValues(wall, "/w").code == ErrorCode::InvalidValue);
    wall.beam.reset();
    CHECK(checkOpenWallValues(wall, "/w").ok());

    const Floor floor = test::squareFloorWithWalls();
    Wall deep = floor.walls[0];
    deep.kind = WallKind::Open;
    deep.beam = 1.9;
    CHECK(checkOpenWall(deep, floor).ok());
    deep.height = 1.0;
    CHECK(checkOpenWall(deep, floor).code == ErrorCode::InvalidValue);

    CHECK(isSolidWall(floor.walls[0]));
    CHECK_FALSE(isSolidWall(deep));
}

TEST_CASE("adding a column gives it an id and undoes", "[commands][columns]")
{
    Project p = test::squareProjectWithWalls();
    const Project before = p;
    Column c = columnAt(2.0, 2.0);
    c.id = "ignored";
    AddColumnCommand add("f1", c);
    CHECK(add.name() == "Add column");
    CHECK(add.changes() == Change::Outdoor);
    CHECK(add.floorId() == "f1");
    test::requireOk(add.apply(p));
    test::requirePlanValid(p.plan);
    REQUIRE(p.plan.floors[0].columns.size() == 1);
    CHECK(p.plan.floors[0].columns[0].id == add.newColumnId());
    CHECK(p.plan.floors[0].columns[0].id.rfind("cl", 0) == 0);
    const Project after = p;
    add.undo(p);
    CHECK(p == before);
    test::requireOk(add.apply(p));
    CHECK(p == after);
}

TEST_CASE("adding a column refuses an unknown floor and bad values", "[commands][columns]")
{
    Project p = test::squareProjectWithWalls();
    const Project before = p;
    AddColumnCommand nowhere("f9", columnAt(1.0, 1.0));
    CHECK(nowhere.apply(p).code == ErrorCode::NotFound);
    Column bad = columnAt(1.0, 1.0);
    bad.width = 9.0;
    AddColumnCommand wide("f1", bad);
    CHECK(wide.apply(p).code == ErrorCode::InvalidValue);
    CHECK(p == before);
}

TEST_CASE("changing, moving and removing a column undo", "[commands][columns]")
{
    Id id;
    Project p = projectWithColumn(columnAt(1.0, 1.0), id);
    const Project before = p;

    Column values = columnAt(2.0, 3.0);
    values.shape = "square";
    values.width = 0.4;
    SetColumnCommand set(id, values);
    test::requireOk(set.apply(p));
    const Column* changed = findColumn(p.plan.floors[0], id);
    REQUIRE(changed);
    CHECK(changed->id == id);
    CHECK(changed->shape == "square");
    CHECK(changed->x == 2.0);
    set.undo(p);
    CHECK(p == before);

    SetColumnCommand first(id, columnAt(1.5, 1.0), 7);
    SetColumnCommand second(id, columnAt(1.8, 1.0), 7);
    test::requireOk(first.apply(p));
    test::requireOk(second.apply(p));
    CHECK(first.mergeWith(second));
    first.undo(p);
    CHECK(p == before);

    SetColumnCommand missing("cl_none", columnAt(0.0, 0.0));
    CHECK(missing.apply(p).code == ErrorCode::NotFound);
    Column bad = columnAt(0.0, 0.0);
    bad.shape = "spiral";
    SetColumnCommand refused(id, bad);
    CHECK(refused.apply(p).code == ErrorCode::InvalidValue);
    CHECK(p == before);

    RemoveColumnCommand remove(id);
    test::requireOk(remove.apply(p));
    CHECK(p.plan.floors[0].columns.empty());
    remove.undo(p);
    CHECK(p == before);
    RemoveColumnCommand none("cl_none");
    CHECK(none.apply(p).code == ErrorCode::NotFound);
}

TEST_CASE("a column can be deleted alone", "[commands][columns]")
{
    Id id;
    Project p = projectWithColumn(columnAt(1.0, 1.0), id);
    const Project before = p;
    const std::vector<Id> alone = {id};
    DeleteBuild one = makeDeleteCommand(p.plan, alone);
    test::requireOk(one.status);
    REQUIRE(one.command);
    test::requireOk(one.command->apply(p));
    CHECK(p.plan.floors[0].columns.empty());
    one.command->undo(p);
    CHECK(p == before);
}

TEST_CASE("setting the kind of a wall undoes and checks the beam", "[commands][openwall]")
{
    Project p = test::squareProjectWithWalls();
    const Project before = p;
    SetWallKindCommand open("w1", WallKind::Open, 0.3);
    CHECK(open.changes() == Change::Walls);
    test::requireOk(open.apply(p));
    CHECK(p.plan.floors[0].walls[0].kind == WallKind::Open);
    CHECK(p.plan.floors[0].walls[0].beam == 0.3);
    test::requirePlanValid(p.plan);
    open.undo(p);
    CHECK(p == before);

    SetWallKindCommand solidBeam("w1", WallKind::Solid, 0.3);
    CHECK(solidBeam.apply(p).code == ErrorCode::InvalidValue);
    SetWallKindCommand missing("w99", WallKind::Open);
    CHECK(missing.apply(p).code == ErrorCode::NotFound);
    CHECK(p == before);
}

TEST_CASE("columns and open walls round trip through the plan file", "[core][columns][openwall][schema]")
{
    Column c = columnAt(1.0, 2.0);
    c.shape = "tapered";
    c.width = 0.4;
    c.topWidth = 0.25;
    c.height = 2.5;
    c.base = 0.2;
    c.capital = 0.15;
    c.rotation = 30.0;
    c.material = "oak_planks";
    Id id;
    Project p = projectWithColumn(c, id);
    SetWallKindCommand open("w1", WallKind::Open, 0.25);
    test::requireOk(open.apply(p));
    const Json json = planToJson(p.plan);
    REQUIRE(json["floors"][0].contains("columns"));
    CHECK(json["floors"][0]["walls"][0]["kind"] == "open");
    CHECK_FALSE(json["floors"][0]["walls"][1].contains("kind"));
    CHECK(test::schemaProblem("plan.schema.json", nlohmann::json::parse(json.dump())).empty());
    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(read.plan == p.plan);

    Project plain = test::squareProjectWithWalls();
    CHECK_FALSE(planToJson(plain.plan)["floors"][0].contains("columns"));
    CHECK_FALSE(planToJson(plain.plan)["floors"][0]["walls"][0].contains("kind"));

    Json bad = json;
    bad["floors"][0]["columns"][0]["shape"] = "spiral";
    CHECK_FALSE(planFromJson(bad).status.ok());
}

TEST_CASE("a round column is one prism with collision, a tapered one is made of faces", "[core][columns]")
{
    const Project p = test::squareProjectWithWalls();
    Column round = columnAt(1.0, 1.0);
    round.id = "cl1";
    const BuildPart part = columnPart(p, round, 0.0, 2.7, "f1_cl1_Column");
    CHECK(part.object == "f1_cl1_Column");
    CHECK(part.kind == "column");
    CHECK(part.id == "cl1");
    REQUIRE(part.prisms.size() == 1);
    CHECK(part.prisms[0].bottom == 0.0);
    CHECK(part.prisms[0].top == Approx(2.7));
    CHECK(part.prisms[0].outline.size() >= 12);
    CHECK(part.faces.empty());
    REQUIRE(part.collision.size() == 1);
    CHECK(isConvexRing(part.collision[0].outline));
    CHECK(part.collision[0].bottom == 0.0);
    CHECK(part.collision[0].top == Approx(2.7));

    Column tapered = round;
    tapered.shape = "tapered";
    const BuildPart cone = columnPart(p, tapered, 0.0, 2.7, "f1_cl1_Column");
    CHECK(cone.prisms.empty());
    const std::size_t sides = findColumnShape("tapered")->section(0.3, 0.225, 0.0).size();
    CHECK(cone.faces.size() == sides + 2);
    for (const PartFace& face : cone.faces) CHECK(face.outline.size() >= 3);

    Column unknown = round;
    unknown.shape = "spiral";
    const BuildPart none = columnPart(p, unknown, 0.0, 2.7, "x");
    CHECK(none.prisms.empty());
    CHECK(none.faces.empty());
    CHECK(columnPart(p, round, 1.0, 1.0, "x").prisms.empty());
}

TEST_CASE("a plinth and a capital add blocks to the column", "[core][columns]")
{
    const Project p = test::squareProjectWithWalls();
    Column c = columnAt(1.0, 1.0);
    c.id = "cl1";
    c.shape = "square";
    c.base = 0.2;
    c.capital = 0.3;
    const BuildPart part = columnPart(p, c, 1.0, 4.0, "f1_cl1_Column");
    REQUIRE(part.prisms.size() == 3);
    CHECK(part.prisms[0].bottom == Approx(1.0));
    CHECK(part.prisms[0].top == Approx(1.2));
    CHECK(part.prisms[1].bottom == Approx(3.7));
    CHECK(part.prisms[1].top == Approx(4.0));
    CHECK(part.prisms[2].bottom == Approx(1.2));
    CHECK(part.prisms[2].top == Approx(3.7));
    const auto width = [](const PartPrism& prism) {
        double low = 1e300;
        double high = -1e300;
        for (const Vec2& v : prism.outline) {
            low = std::min(low, v.x);
            high = std::max(high, v.x);
        }
        return high - low;
    };
    CHECK(width(part.prisms[0]) == Approx(0.3 * kColumnBlockScale));
    CHECK(width(part.prisms[2]) == Approx(0.3));
}

TEST_CASE("columns are built as parts of their floor", "[core][columns]")
{
    Id id;
    Column c = columnAt(2.0, 2.0);
    c.height = 2.4;
    Project p = projectWithColumn(c, id);
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partOf(plan, id, "column");
    REQUIRE(part);
    CHECK(part->object.find("_Column") != std::string::npos);
    REQUIRE_FALSE(part->prisms.empty());
    CHECK(part->prisms[0].top == Approx(2.4));
    CHECK_FALSE(hasProblem(plan, "column_inside_wall", id));
}

TEST_CASE("a column inside a wall is reported but still built", "[core][columns]")
{
    Id id;
    Project p = projectWithColumn(columnAt(2.0, 0.0), id);
    const BuildPlan plan = makeBuildPlan(p, {});
    CHECK(hasProblem(plan, "column_inside_wall", id));
    CHECK(partOf(plan, id, "column") != nullptr);
}

TEST_CASE("a plan without columns or open walls builds no column or beam parts", "[core][columns][openwall]")
{
    const Project p = test::squareProjectWithWalls();
    const BuildPlan plan = makeBuildPlan(p, {});
    for (const BuildPart& part : plan.floorParts.at(0)) {
        CHECK(part.kind != "column");
        CHECK(part.kind != "beam");
    }
    CHECK_FALSE(std::any_of(plan.problems.begin(), plan.problems.end(), [](const BuildProblem& problem) {
        return problem.code.rfind("column_", 0) == 0 || problem.code == "opening_on_open_wall";
    }));
}

TEST_CASE("an open wall builds no wall faces and no collision", "[core][openwall]")
{
    Project p = test::squareProjectWithWalls();
    const BuildPlan closed = makeBuildPlan(p, {});
    SetWallKindCommand open("w1", WallKind::Open);
    test::requireOk(open.apply(p));
    const BuildPlan plan = makeBuildPlan(p, {});

    CHECK(std::fabs(solidArea(plan)) < std::fabs(solidArea(closed)));
    for (const WallSolid& solid : plan.floors[0].wallSolids) {
        for (const WallRing* ring : {&solid.outline}) {
            for (const WallEdge& edge : ring->edges) {
                if (edge.side) CHECK(edge.wall != "w1");
            }
        }
    }
    std::size_t closedPieces = 0;
    for (const CollisionShape& shape : closed.collision.at(0)) {
        if (shape.kind == CollisionTargetKind::Walls) closedPieces = shape.pieces.size();
    }
    std::size_t openPieces = 0;
    for (const CollisionShape& shape : plan.collision.at(0)) {
        if (shape.kind == CollisionTargetKind::Walls) openPieces = shape.pieces.size();
    }
    CHECK(openPieces < closedPieces);
}

TEST_CASE("an opening on an open wall is left out and reported", "[core][openwall]")
{
    Project p = test::squareProjectWithWalls();
    AddOpeningCommand add(test::doorOn("w1", 2.0));
    test::requireOk(add.apply(p));
    const Id doorId = p.plan.floors[0].openings[0].id;
    CHECK(makeBuildPlan(p, {}).floors[0].openings.size() == 1);
    SetWallKindCommand open("w1", WallKind::Open);
    test::requireOk(open.apply(p));
    const BuildPlan plan = makeBuildPlan(p, {});
    CHECK(plan.floors[0].openings.empty());
    CHECK(hasProblem(plan, "opening_on_open_wall", doorId));
    CHECK_FALSE(hasProblem(plan, "opening_does_not_fit", doorId));
}

TEST_CASE("an open wall with a beam builds a beam along its top", "[core][openwall]")
{
    Project p = test::squareProjectWithWalls();
    SetWallKindCommand open("w1", WallKind::Open, 0.4);
    test::requireOk(open.apply(p));
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* beam = partOf(plan, "w1", "beam");
    REQUIRE(beam);
    CHECK(beam->object.find("_Beam") != std::string::npos);
    REQUIRE_FALSE(beam->prisms.empty());
    const double top = wallHeight(p.plan.floors[0], p.plan.floors[0].walls[0]);
    CHECK(beam->prisms[0].top == Approx(top));
    CHECK(beam->prisms[0].bottom == Approx(top - 0.4));
    CHECK_FALSE(beam->collision.empty());

    SetWallKindCommand without("w1", WallKind::Open);
    test::requireOk(without.apply(p));
    CHECK(partOf(makeBuildPlan(p, {}), "w1", "beam") == nullptr);
}

TEST_CASE("a beam deeper than the wall is cut to fit and reported", "[core][openwall]")
{
    Project p = test::squareProjectWithWalls();
    SetWallKindCommand open("w1", WallKind::Open, 1.0);
    test::requireOk(open.apply(p));
    p.plan.floors[0].walls[0].height = 0.5;
    const BuildPlan plan = makeBuildPlan(p, {});
    CHECK(hasProblem(plan, "open_wall_beam_too_deep", "w1"));
    const BuildPart* beam = partOf(plan, "w1", "beam");
    REQUIRE(beam);
    CHECK(beam->prisms[0].bottom == Approx(0.0));
    CHECK(beam->prisms[0].top == Approx(0.5));
}

TEST_CASE("the slab still reaches the outer face of an open wall", "[core][openwall]")
{
    Project p = test::squareProjectWithWalls();
    const BuildPlan closed = makeBuildPlan(p, {});
    SetWallKindCommand open("w1", WallKind::Open);
    test::requireOk(open.apply(p));
    const BuildPlan plan = makeBuildPlan(p, {});
    CHECK(plan.floors[0].slab.polygons == closed.floors[0].slab.polygons);
}

TEST_CASE("canopy posts include columns within reach", "[core][columns][canopies]")
{
    Floor floor = test::squareFloorWithWalls();
    Canopy canopy;
    canopy.outline = {{6.0, 0.0}, {9.0, 0.0}, {9.0, 2.0}, {6.0, 2.0}};
    Column close = columnAt(6.2, 0.2);
    close.id = "cl1";
    Column distant = columnAt(20.0, 20.0);
    distant.id = "cl2";
    floor.columns = {close, distant};
    CHECK(canopyPosts(floor, canopy) == std::vector<Id>{"cl1"});
}

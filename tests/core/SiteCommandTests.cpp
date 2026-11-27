#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/Command.h>
#include <plynth/core/Site.h>
#include <plynth/core/commands/DeleteCommands.h>
#include <plynth/core/commands/SiteCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using Catch::Approx;

namespace {

// A fence along the front of the square with one gate in it.
SiteBoundary frontFence()
{
    SiteBoundary fence;
    fence.points = {{-2.0, -3.0}, {8.0, -3.0}};
    Gate gate;
    gate.offset = 4.0;
    gate.width = 1.0;
    fence.gates = {gate};
    return fence;
}

// A path in front of the square.
SiteSurface frontPath()
{
    SiteSurface path;
    path.kind = SiteSurfaceKind::Path;
    path.outline = {{1.5, -3.0}, {2.5, -3.0}, {2.5, -0.1}, {1.5, -0.1}};
    return path;
}

// The square project with fence sb1 (gate g1) and surfaces ss1 and ss2 on its site.
Project projectWithSite()
{
    Project p = squareProjectWithWalls();
    SiteBoundary fence = frontFence();
    fence.id = "sb1";
    fence.gates[0].id = "g1";
    p.plan.site.boundaries.push_back(fence);
    SiteBoundary wall = frontFence();
    wall.id = "sb2";
    wall.kind = BoundaryKind::Wall;
    wall.points = {{-2.0, 8.0}, {8.0, 8.0}};
    wall.gates.clear();
    p.plan.site.boundaries.push_back(wall);
    SiteSurface path = frontPath();
    path.id = "ss1";
    p.plan.site.surfaces.push_back(path);
    SiteSurface lawn = frontPath();
    lawn.id = "ss2";
    lawn.kind = SiteSurfaceKind::Lawn;
    lawn.outline = {{5.0, 0.0}, {8.0, 0.0}, {8.0, 4.0}, {5.0, 4.0}};
    p.plan.site.surfaces.push_back(lawn);
    requirePlanValid(p.plan);
    return p;
}

}

TEST_CASE("AddBoundaryCommand adds a fence with new ids for it and its gates, the same on redo", "[site][commands]")
{
    Project p = squareProjectWithWalls();
    const Project before = p;
    SiteBoundary values = frontFence();
    values.id = "ignored";
    values.gates[0].id = "ignored_too";
    AddBoundaryCommand add(values);
    CHECK(add.newBoundaryId().empty());
    CHECK(add.name() == "Add fence");
    CHECK(add.changes() == Change::Outdoor);
    CHECK(add.floorId().empty());
    requireOk(add.apply(p));
    requirePlanValid(p.plan);
    const Id id = add.newBoundaryId();
    CHECK(id.rfind("sb", 0) == 0);
    CHECK(isValidId(id));
    REQUIRE(p.plan.site.boundaries.size() == 1);
    const SiteBoundary added = p.plan.site.boundaries[0];
    CHECK(added.id == id);
    REQUIRE(added.gates.size() == 1);
    CHECK(added.gates[0].id.rfind("g", 0) == 0);
    CHECK(added.gates[0].id != "ignored_too");
    CHECK(isValidId(added.gates[0].id));

    add.undo(p);
    CHECK(p.plan == before.plan);
    requireOk(add.apply(p));
    REQUIRE(p.plan.site.boundaries.size() == 1);
    CHECK(p.plan.site.boundaries[0] == added);
}

TEST_CASE("AddBoundaryCommand gives several gates different ids", "[site][commands]")
{
    Project p = squareProjectWithWalls();
    SiteBoundary values = frontFence();
    Gate second;
    second.offset = 7.0;
    second.width = 1.5;
    values.gates.push_back(second);
    AddBoundaryCommand add(values);
    requireOk(add.apply(p));
    requirePlanValid(p.plan);
    const SiteBoundary& added = p.plan.site.boundaries[0];
    REQUIRE(added.gates.size() == 2);
    CHECK(added.gates[0].id != added.gates[1].id);
}

TEST_CASE("AddBoundaryCommand refuses a line too short or a gate off its line and changes nothing", "[site][commands]")
{
    Project p = squareProjectWithWalls();
    const Project before = p;
    SiteBoundary shortLine = frontFence();
    shortLine.points = {{0.0, -3.0}, {0.05, -3.0}};
    shortLine.gates.clear();
    AddBoundaryCommand a(shortLine);
    const Status s1 = a.apply(p);
    CHECK(s1.code == ErrorCode::InvalidValue);
    CHECK(s1.message == "Each piece of a fence line must be at least 0.1 m long.");
    CHECK(p.plan == before.plan);

    SiteBoundary offLine = frontFence();
    offLine.gates[0].offset = 9.8;
    AddBoundaryCommand b(offLine);
    const Status s2 = b.apply(p);
    CHECK(s2.code == ErrorCode::InvalidValue);
    CHECK(s2.message == "The gate must lie wholly on one straight piece of the fence line.");
    CHECK(p.plan == before.plan);

    SiteBoundary wall = frontFence();
    wall.kind = BoundaryKind::Wall;
    AddBoundaryCommand c(wall);
    CHECK(c.name() == "Add boundary wall");
    requireOk(c.apply(p));
    CHECK(p.plan.site.boundaries[0].kind == BoundaryKind::Wall);
}

TEST_CASE("SetBoundaryCommand replaces the values, gives new gates ids and undoes", "[site][commands]")
{
    Project p = projectWithSite();
    const Project before = p;
    SiteBoundary values = p.plan.site.boundaries[0];
    values.height = 1.8;
    values.style = "flat_bars";
    Gate added;
    added.offset = 7.0;
    added.width = 1.2;
    added.sliding = true;
    values.gates.push_back(added);
    SetBoundaryCommand set("sb1", values);
    CHECK(set.name() == "Change fence");
    requireOk(set.apply(p));
    requirePlanValid(p.plan);
    const SiteBoundary changed = p.plan.site.boundaries[0];
    CHECK(changed.id == "sb1");
    CHECK(changed.height == Approx(1.8));
    CHECK(changed.style == "flat_bars");
    REQUIRE(changed.gates.size() == 2);
    CHECK(changed.gates[0].id == "g1");
    CHECK(isValidId(changed.gates[1].id));
    CHECK(changed.gates[1].id != "g1");
    CHECK(set.changes() == Change::Outdoor);

    set.undo(p);
    CHECK(p.plan == before.plan);
    requireOk(set.apply(p));
    CHECK(p.plan.site.boundaries[0] == changed);
}

TEST_CASE("SetBoundaryCommand refuses an unknown boundary, bad values and gate ids in use", "[site][commands]")
{
    Project p = projectWithSite();
    const Project before = p;
    SiteBoundary values = p.plan.site.boundaries[0];
    SetBoundaryCommand missing("sb9", values);
    CHECK(missing.apply(p).code == ErrorCode::NotFound);

    values.height = 5.0;
    SetBoundaryCommand tooTall("sb1", values);
    CHECK(tooTall.apply(p).code == ErrorCode::InvalidValue);

    values = p.plan.site.boundaries[0];
    values.gates[0].id = "w1";
    SetBoundaryCommand taken("sb1", values);
    const Status s = taken.apply(p);
    CHECK(s.code == ErrorCode::AlreadyExists);
    CHECK(s.message == "The id w1 is already used.");

    values = p.plan.site.boundaries[0];
    values.gates.push_back(values.gates[0]);
    values.gates[1].offset = 7.0;
    SetBoundaryCommand twice("sb1", values);
    CHECK(twice.apply(p).code == ErrorCode::AlreadyExists);
    CHECK(p.plan == before.plan);
}

TEST_CASE("SetBoundaryCommand merges a drag with the same key into one step", "[site][commands]")
{
    Project p = projectWithSite();
    const Project before = p;
    SiteBoundary first = p.plan.site.boundaries[0];
    first.points[1].x = 9.0;
    SiteBoundary second = first;
    second.points[1].x = 10.0;
    SetBoundaryCommand a("sb1", first, 7);
    SetBoundaryCommand b("sb1", second, 7);
    SetBoundaryCommand other("sb1", second, 8);
    SetBoundaryCommand unkeyed("sb1", second);
    requireOk(a.apply(p));
    requireOk(b.apply(p));
    CHECK_FALSE(a.mergeWith(other));
    CHECK_FALSE(a.mergeWith(unkeyed));
    CHECK(a.mergeWith(b));
    b.undo(p);
    a.undo(p);
    CHECK(p.plan == before.plan);
    requireOk(a.apply(p));
    CHECK(p.plan.site.boundaries[0].points[1].x == Approx(10.0));
}

TEST_CASE("RemoveBoundaryCommand takes out a boundary with its gates and puts it back in place", "[site][commands]")
{
    Project p = projectWithSite();
    const Project before = p;
    RemoveBoundaryCommand remove("sb1");
    requireOk(remove.apply(p));
    CHECK(remove.name() == "Remove fence");
    REQUIRE(p.plan.site.boundaries.size() == 1);
    CHECK(p.plan.site.boundaries[0].id == "sb2");
    CHECK_FALSE(idInUse(p.plan, "g1"));
    remove.undo(p);
    CHECK(p.plan == before.plan);

    RemoveBoundaryCommand missing("sb9");
    CHECK(missing.apply(p).code == ErrorCode::NotFound);
    CHECK(p.plan == before.plan);
}

TEST_CASE("AddSiteSurfaceCommand adds a surface on top of the others, the same on redo", "[site][commands]")
{
    Project p = projectWithSite();
    const Project before = p;
    SiteSurface values = frontPath();
    values.id = "ignored";
    values.kind = SiteSurfaceKind::Driveway;
    AddSiteSurfaceCommand add(values);
    CHECK(add.newSurfaceId().empty());
    CHECK(add.name() == "Add driveway");
    requireOk(add.apply(p));
    requirePlanValid(p.plan);
    const Id id = add.newSurfaceId();
    CHECK(id.rfind("ss", 0) == 0);
    REQUIRE(p.plan.site.surfaces.size() == 3);
    CHECK(p.plan.site.surfaces[2].id == id);
    CHECK(add.changes() == Change::Outdoor);
    add.undo(p);
    CHECK(p.plan == before.plan);
    requireOk(add.apply(p));
    CHECK(p.plan.site.surfaces[2].id == id);

    SiteSurface tiny = frontPath();
    tiny.outline = {{0.0, 0.0}, {0.05, 0.0}, {0.05, 0.05}};
    AddSiteSurfaceCommand bad(tiny);
    CHECK(bad.apply(p).code == ErrorCode::InvalidValue);
}

TEST_CASE("SetSiteSurfaceCommand changes a surface, merges a drag and undoes", "[site][commands]")
{
    Project p = projectWithSite();
    const Project before = p;
    SiteSurface values = p.plan.site.surfaces[0];
    values.thickness = 0.12;
    values.material = "concrete";
    SetSiteSurfaceCommand set("ss1", values, 3);
    CHECK(set.name() == "Change path");
    requireOk(set.apply(p));
    CHECK(p.plan.site.surfaces[0].thickness == Approx(0.12));
    CHECK(p.plan.site.surfaces[0].id == "ss1");

    SiteSurface moved = values;
    moved.outline[0].x = 1.0;
    SetSiteSurfaceCommand next("ss1", moved, 3);
    requireOk(next.apply(p));
    CHECK(set.mergeWith(next));
    next.undo(p);
    set.undo(p);
    CHECK(p.plan == before.plan);

    SetSiteSurfaceCommand missing("ss9", values);
    CHECK(missing.apply(p).code == ErrorCode::NotFound);
    values.thickness = 0.8;
    SetSiteSurfaceCommand thick("ss1", values);
    CHECK(thick.apply(p).code == ErrorCode::InvalidValue);
    CHECK(p.plan == before.plan);
}

TEST_CASE("RemoveSiteSurfaceCommand keeps the overlap order on undo", "[site][commands]")
{
    Project p = projectWithSite();
    const Project before = p;
    RemoveSiteSurfaceCommand remove("ss1");
    requireOk(remove.apply(p));
    CHECK(remove.name() == "Remove path");
    REQUIRE(p.plan.site.surfaces.size() == 1);
    CHECK(p.plan.site.surfaces[0].id == "ss2");
    remove.undo(p);
    CHECK(p.plan == before.plan);
    RemoveSiteSurfaceCommand missing("ss9");
    CHECK(missing.apply(p).code == ErrorCode::NotFound);
}

TEST_CASE("SetSiteGroundCommand and SetFoundationCommand set their values and undo", "[site][commands]")
{
    Project p = squareProjectWithWalls();
    const Project before = p;

    SiteGround ground;
    ground.enabled = true;
    ground.margin = 25.0;
    ground.material = "grass";
    SetSiteGroundCommand setGround(ground);
    CHECK(setGround.name() == "Change ground");
    CHECK(setGround.changes() == Change::Outdoor);
    requireOk(setGround.apply(p));
    CHECK(p.plan.site.ground == ground);
    requirePlanValid(p.plan);
    setGround.undo(p);
    CHECK(p.plan == before.plan);
    ground.margin = 600.0;
    SetSiteGroundCommand badGround(ground);
    CHECK(badGround.apply(p).code == ErrorCode::InvalidValue);
    CHECK(p.plan == before.plan);

    Foundation band;
    band.enabled = true;
    band.height = 0.6;
    band.stepOut = 0.05;
    band.material = "concrete";
    SetFoundationCommand setBand(band);
    CHECK(setBand.name() == "Change foundation band");
    CHECK(setBand.changes() == Change::Outdoor);
    requireOk(setBand.apply(p));
    CHECK(p.plan.foundation == band);
    requirePlanValid(p.plan);
    setBand.undo(p);
    CHECK(p.plan == before.plan);
    band.stepOut = 0.5;
    SetFoundationCommand badBand(band);
    const Status s = badBand.apply(p);
    CHECK(s.code == ErrorCode::InvalidValue);
    CHECK(s.message == "The foundation step out must be from 0 to 0.3 metres.");
    CHECK(p.plan == before.plan);
}

TEST_CASE("makeDeleteCommand removes gates, boundaries and surfaces in one undo step", "[site][commands]")
{
    Project p = projectWithSite();
    const Project before = p;
    const std::vector<Id> ids{"ss1", "g1", "sb2"};
    DeleteBuild build = makeDeleteCommand(p.plan, ids);
    requireOk(build.status);
    CHECK(build.removes.site == std::vector<Id>{"g1", "sb2", "ss1"});
    requireOk(build.command->apply(p));
    requirePlanValid(p.plan);
    REQUIRE(p.plan.site.boundaries.size() == 1);
    CHECK(p.plan.site.boundaries[0].gates.empty());
    REQUIRE(p.plan.site.surfaces.size() == 1);
    CHECK(p.plan.site.surfaces[0].id == "ss2");
    build.command->undo(p);
    CHECK(p.plan == before.plan);

    // A gate named with its own boundary goes with the boundary.
    const std::vector<Id> both{"g1", "sb1"};
    DeleteBuild whole = makeDeleteCommand(p.plan, both);
    requireOk(whole.status);
    CHECK(whole.removes.site == std::vector<Id>{"sb1"});

    // Site ids may go with the objects of one floor.
    const std::vector<Id> mixed{"ss2", "w1"};
    DeleteBuild withWall = makeDeleteCommand(p.plan, mixed);
    requireOk(withWall.status);
    CHECK(withWall.removes.walls == std::vector<Id>{"w1"});
    CHECK(withWall.removes.site == std::vector<Id>{"ss2"});

    const std::vector<Id> unknown{"sb9"};
    CHECK(makeDeleteCommand(p.plan, unknown).status.code == ErrorCode::NotFound);
}

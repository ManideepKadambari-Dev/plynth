#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/CommandStack.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/SlatScreens.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/commands/DeleteCommands.h>
#include <plynth/core/commands/SlatScreenCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// A screen on the wall w1 of the square, on its outer (left) face, with the screen defaults.
SlatScreen screenOnW1()
{
    SlatScreen s;
    s.wall = "w1";
    s.side = WallSide::Left;
    return s;
}

// The square project with one screen added by a command, and that screen's id.
Project projectWithScreen(const SlatScreen& screen, Id& id)
{
    Project p = test::squareProjectWithWalls();
    AddSlatScreenCommand add("f1", screen);
    test::requireOk(add.apply(p));
    id = add.newSlatScreenId();
    return p;
}

// The part the first floor got for a screen. Null when there is none.
const BuildPart* partFor(const BuildPlan& plan, const Id& id)
{
    for (const BuildPart& part : plan.floorParts.at(0)) {
        if (part.id == id) return &part;
    }
    return nullptr;
}

// The smallest and largest plan x and y of a prism's outline.
struct Box {
    double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
};
Box boxOf(const std::vector<Vec2>& outline)
{
    Box box;
    for (const Vec2& world : outline) {
        const Vec2 p = worldToPlan(world);
        box.x0 = std::min(box.x0, p.x);
        box.x1 = std::max(box.x1, p.x);
        box.y0 = std::min(box.y0, p.y);
        box.y1 = std::max(box.y1, p.y);
    }
    return box;
}

// The area of a ring in world X and Y, positive when it runs anticlockwise.
double areaOf(const std::vector<Vec2>& ring)
{
    double twice = 0.0;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec2& a = ring[i];
        const Vec2& b = ring[(i + 1) % ring.size()];
        twice += a.x * b.y - b.x * a.y;
    }
    return twice / 2.0;
}

}

TEST_CASE("slats fill the range evenly and stay inside it", "[core][slats]")
{
    SlatScreen s = screenOnW1();
    const SlatLayout layout = layoutSlats(s, 4.0, 2.7);
    CHECK_FALSE(layout.cut);
    REQUIRE(layout.slats.size() == 40);
    CHECK(layout.slats.front().low == Approx(0.02));
    CHECK(layout.slats.back().high == Approx(3.98));
    for (std::size_t i = 0; i < layout.slats.size(); ++i) {
        CHECK(layout.slats[i].high - layout.slats[i].low == Approx(0.06));
        if (i > 0) CHECK(layout.slats[i].low - layout.slats[i - 1].high == Approx(0.04));
    }
    CHECK(layout.bottom == 0.0);
    CHECK(layout.top == Approx(2.7));
}

TEST_CASE("a range inside the wall limits the slats", "[core][slats]")
{
    SlatScreen s = screenOnW1();
    s.start = 1.0;
    s.end = 2.0;
    s.slatWidth = 0.1;
    s.gap = 0.1;
    const SlatLayout layout = layoutSlats(s, 4.0, 2.7);
    CHECK_FALSE(layout.cut);
    REQUIRE(layout.slats.size() == 5);
    CHECK(layout.slats.front().low >= 1.0 - 1e-9);
    CHECK(layout.slats.back().high <= 2.0 + 1e-9);
    CHECK(layout.slats.front().low - 1.0 == Approx(2.0 - layout.slats.back().high));
}

TEST_CASE("a range past the wall is cut to it and reported", "[core][slats]")
{
    SlatScreen s = screenOnW1();
    s.start = 3.0;
    s.end = 9.0;
    s.top = 5.0;
    const SlatLayout layout = layoutSlats(s, 4.0, 2.7);
    CHECK(layout.cut);
    CHECK(layout.to == 4.0);
    CHECK(layout.top == Approx(2.7));
    REQUIRE_FALSE(layout.slats.empty());
    CHECK(layout.slats.back().high <= 4.0 + 1e-9);

    s.start = 4.5;
    const SlatLayout none = layoutSlats(s, 4.0, 2.7);
    CHECK(none.cut);
    CHECK(none.slats.empty());
}

TEST_CASE("horizontal slats stack up the height", "[core][slats]")
{
    SlatScreen s = screenOnW1();
    s.direction = "horizontal";
    s.bottom = 0.5;
    s.top = 2.5;
    const SlatLayout layout = layoutSlats(s, 4.0, 2.7);
    REQUIRE_FALSE(layout.slats.empty());
    CHECK(layout.slats.front().low >= 0.5 - 1e-9);
    CHECK(layout.slats.back().high <= 2.5 + 1e-9);
    CHECK(layout.from == 0.0);
    CHECK(layout.to == 4.0);
}

TEST_CASE("too many slats are refused by the layout", "[core][slats]")
{
    SlatScreen s = screenOnW1();
    s.slatWidth = 0.01;
    s.gap = 0.005;
    const SlatLayout layout = layoutSlats(s, 100.0, 2.7);
    CHECK(layout.tooMany);
    CHECK(layout.slats.empty());
}

TEST_CASE("slat screen values are checked", "[core][slats]")
{
    CHECK(checkSlatScreen(screenOnW1()).ok());
    const auto refused = [](auto change) {
        SlatScreen s = screenOnW1();
        change(s);
        return checkSlatScreen(s).code == ErrorCode::InvalidValue;
    };
    CHECK(refused([](SlatScreen& s) { s.offset = 3.0; }));
    CHECK(refused([](SlatScreen& s) { s.offset = -0.1; }));
    CHECK(refused([](SlatScreen& s) { s.slatWidth = 0.0; }));
    CHECK(refused([](SlatScreen& s) { s.slatDepth = 0.8; }));
    CHECK(refused([](SlatScreen& s) { s.gap = 0.0; }));
    CHECK(refused([](SlatScreen& s) { s.bottom = 2.0; s.top = 1.0; }));
    CHECK(refused([](SlatScreen& s) { s.start = 2.0; s.end = 1.0; }));
    CHECK(refused([](SlatScreen& s) { s.start = -1.0; }));
    CHECK(refused([](SlatScreen& s) { s.direction = "diagonal"; }));
    CHECK(refused([](SlatScreen& s) { s.material = "bad name!"; }));
    CHECK(refused([](SlatScreen& s) { s.offset = std::nan(""); }));
}

TEST_CASE("adding a slat screen gives it an id and undoes", "[commands][slats]")
{
    Project p = test::squareProjectWithWalls();
    const Project before = p;
    SlatScreen s = screenOnW1();
    s.id = "ignored";
    AddSlatScreenCommand add("f1", s);
    CHECK(add.name() == "Add slat screen");
    CHECK(add.changes() == Change::Outdoor);
    CHECK(add.floorId() == "f1");
    test::requireOk(add.apply(p));
    test::requirePlanValid(p.plan);
    REQUIRE(p.plan.floors[0].slatScreens.size() == 1);
    const SlatScreen& made = p.plan.floors[0].slatScreens[0];
    CHECK(made.id == add.newSlatScreenId());
    CHECK(made.id.rfind("sl", 0) == 0);
    const Project after = p;
    add.undo(p);
    CHECK(p == before);
    test::requireOk(add.apply(p));
    CHECK(p == after);
}

TEST_CASE("adding a slat screen refuses an unknown floor, wall and bad values", "[commands][slats]")
{
    Project p = test::squareProjectWithWalls();
    const Project before = p;
    AddSlatScreenCommand nowhere("f9", screenOnW1());
    CHECK(nowhere.apply(p).code == ErrorCode::NotFound);
    SlatScreen noWall = screenOnW1();
    noWall.wall = "w99";
    AddSlatScreenCommand wallless("f1", noWall);
    CHECK(wallless.apply(p).code == ErrorCode::NotFound);
    SlatScreen bad = screenOnW1();
    bad.slatWidth = 5.0;
    AddSlatScreenCommand wide("f1", bad);
    CHECK(wide.apply(p).code == ErrorCode::InvalidValue);
    CHECK(p == before);
}

TEST_CASE("changing and removing a slat screen undo", "[commands][slats]")
{
    Id id;
    Project p = projectWithScreen(screenOnW1(), id);
    const Project before = p;

    SlatScreen values = screenOnW1();
    values.wall = "w2";
    values.gap = 0.1;
    values.material = "oak_planks";
    SetSlatScreenCommand set(id, values);
    test::requireOk(set.apply(p));
    const SlatScreen* changed = findSlatScreen(p.plan.floors[0], id);
    REQUIRE(changed);
    CHECK(changed->id == id);
    CHECK(changed->wall == "w2");
    CHECK(changed->gap == 0.1);
    set.undo(p);
    CHECK(p == before);

    SetSlatScreenCommand missing("sl_none", screenOnW1());
    CHECK(missing.apply(p).code == ErrorCode::NotFound);
    SlatScreen otherWall = screenOnW1();
    otherWall.wall = "w99";
    SetSlatScreenCommand wrongWall(id, otherWall);
    CHECK(wrongWall.apply(p).code == ErrorCode::NotFound);
    CHECK(p == before);

    RemoveSlatScreenCommand remove(id);
    test::requireOk(remove.apply(p));
    CHECK(p.plan.floors[0].slatScreens.empty());
    remove.undo(p);
    CHECK(p == before);
    RemoveSlatScreenCommand none("sl_none");
    CHECK(none.apply(p).code == ErrorCode::NotFound);
}

TEST_CASE("deleting a wall takes its slat screen with it, and a screen can be deleted alone", "[commands][slats]")
{
    Id id;
    Project p = projectWithScreen(screenOnW1(), id);
    const Project before = p;
    const std::vector<Id> alone = {id};
    DeleteBuild one = makeDeleteCommand(p.plan, alone);
    test::requireOk(one.status);
    REQUIRE(one.command);
    CHECK(one.removes.slatScreens == std::vector<Id>{id});
    test::requireOk(one.command->apply(p));
    CHECK(p.plan.floors[0].slatScreens.empty());
    one.command->undo(p);
    CHECK(p == before);

    const std::vector<Id> wall = {"w1"};
    DeleteBuild withWall = makeDeleteCommand(p.plan, wall);
    test::requireOk(withWall.status);
    CHECK(withWall.removes.slatScreens == std::vector<Id>{id});
    test::requireOk(withWall.command->apply(p));
    CHECK(p.plan.floors[0].slatScreens.empty());
    test::requirePlanValid(p.plan);
    withWall.command->undo(p);
    CHECK(p == before);
}

TEST_CASE("slat screens round trip through the plan file and fit the schema", "[core][slats][schema]")
{
    Id id;
    SlatScreen s = screenOnW1();
    s.start = 0.5;
    s.end = 3.0;
    s.offset = 0.25;
    s.bottom = 0.2;
    s.top = 2.4;
    s.slatWidth = 0.08;
    s.slatDepth = 0.05;
    s.gap = 0.03;
    s.direction = "horizontal";
    s.material = "oak_planks";
    Project p = projectWithScreen(s, id);
    const Json json = planToJson(p.plan);
    REQUIRE(json["floors"][0].contains("slat_screens"));
    CHECK(test::schemaProblem("plan.schema.json", nlohmann::json::parse(json.dump())).empty());
    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(read.plan == p.plan);

    Project plain = test::squareProjectWithWalls();
    CHECK_FALSE(planToJson(plain.plan)["floors"][0].contains("slat_screens"));
    Id otherId;
    Project defaults = projectWithScreen(screenOnW1(), otherId);
    const PlanRead again = planFromJson(planToJson(defaults.plan));
    test::requireOk(again.status);
    CHECK(again.plan == defaults.plan);
    CHECK_FALSE(again.plan.floors[0].slatScreens[0].start.has_value());
    CHECK_FALSE(again.plan.floors[0].slatScreens[0].top.has_value());
}

TEST_CASE("a plan file with a bad slat screen is refused", "[core][slats]")
{
    Id id;
    Project p = projectWithScreen(screenOnW1(), id);
    Json json = planToJson(p.plan);
    json["floors"][0]["slat_screens"][0]["gap"] = 5.0;
    CHECK_FALSE(planFromJson(json).status.ok());
    json = planToJson(p.plan);
    json["floors"][0]["slat_screens"][0]["direction"] = "up";
    CHECK_FALSE(planFromJson(json).status.ok());
    json = planToJson(p.plan);
    json["floors"][0]["slat_screens"][0]["colour"] = "red";
    CHECK_FALSE(planFromJson(json).status.ok());
}

TEST_CASE("a vertical screen builds one box a slat in front of the wall", "[core][slats][parts]")
{
    Id id;
    Project p = projectWithScreen(screenOnW1(), id);
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partFor(plan, id);
    REQUIRE(part);
    CHECK(part->object == "f1_" + id + "_SlatScreen");
    CHECK(part->kind == "slat_screen");
    CHECK(part->uv == PartUv::Grain);
    CHECK_FALSE(part->bevel);
    REQUIRE(part->prisms.size() == 40);
    const double height = wallHeight(p.plan.floors[0], p.plan.floors[0].walls[0]);
    double lastX = -1.0;
    for (const PartPrism& prism : part->prisms) {
        const Box box = boxOf(prism.outline);
        CHECK(areaOf(prism.outline) > 0.0);
        CHECK(box.x1 - box.x0 == Approx(0.06));
        CHECK(box.x0 >= 0.0);
        CHECK(box.x1 <= 4.0);
        CHECK(box.y1 - box.y0 == Approx(0.04));
        CHECK(box.y1 == Approx(-0.2));
        CHECK(prism.bottom == Approx(0.0));
        CHECK(prism.top == Approx(height));
        CHECK(prism.slot == part->prisms[0].slot);
        if (lastX >= 0.0) CHECK(box.x0 - lastX == Approx(0.1));
        lastX = box.x0;
    }
    REQUIRE(part->collision.size() == 1);
    const Box collision = boxOf(part->collision[0].outline);
    CHECK(collision.x0 == Approx(0.02));
    CHECK(collision.x1 == Approx(3.98));
    CHECK(part->collision[0].top == Approx(height));
    CHECK(std::none_of(plan.problems.begin(), plan.problems.end(), [&](const BuildProblem& b) { return b.object == id; }));
}

TEST_CASE("the right side puts the screen on the room side and a range limits it", "[core][slats][parts]")
{
    SlatScreen s = screenOnW1();
    s.side = WallSide::Right;
    s.start = 1.0;
    s.end = 2.0;
    s.offset = 0.3;
    s.bottom = 0.5;
    s.top = 2.0;
    Id id;
    Project p = projectWithScreen(s, id);
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partFor(plan, id);
    REQUIRE(part);
    REQUIRE_FALSE(part->prisms.empty());
    for (const PartPrism& prism : part->prisms) {
        const Box box = boxOf(prism.outline);
        CHECK(box.x0 >= 1.0 - 1e-9);
        CHECK(box.x1 <= 2.0 + 1e-9);
        CHECK(box.y0 == Approx(0.4));
        CHECK(prism.bottom == Approx(0.5));
        CHECK(prism.top == Approx(2.0));
    }
}

TEST_CASE("a horizontal screen builds long boards stacked up the wall", "[core][slats][parts]")
{
    SlatScreen s = screenOnW1();
    s.direction = "horizontal";
    s.bottom = 0.5;
    s.top = 2.5;
    Id id;
    Project p = projectWithScreen(s, id);
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partFor(plan, id);
    REQUIRE(part);
    CHECK(part->prisms.size() == 20);
    for (const PartPrism& prism : part->prisms) {
        const Box box = boxOf(prism.outline);
        CHECK(box.x0 == Approx(0.0));
        CHECK(box.x1 == Approx(4.0));
        CHECK(prism.top - prism.bottom == Approx(0.06));
        CHECK(prism.bottom >= 0.5 - 1e-9);
        CHECK(prism.top <= 2.5 + 1e-9);
    }
    REQUIRE(part->collision.size() == 1);
    CHECK(part->collision[0].bottom >= 0.5 - 1e-9);
    CHECK(part->collision[0].top <= 2.5 + 1e-9);
}

TEST_CASE("a screen on an upper floor stands at that floor's level", "[core][slats][parts]")
{
    Project p = test::squareProjectWithWalls();
    Floor upper = test::squareFloorWithWalls();
    upper.id = "f2";
    upper.name = "Floor 2";
    for (Point& point : upper.points) point.id = "u" + point.id;
    for (Wall& wall : upper.walls) {
        wall.id = "u" + wall.id;
        wall.from = "u" + wall.from;
        wall.to = "u" + wall.to;
    }
    p.plan.floors.push_back(upper);
    SlatScreen s = screenOnW1();
    s.wall = "uw1";
    AddSlatScreenCommand add("f2", s);
    test::requireOk(add.apply(p));
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = nullptr;
    for (const BuildPart& candidate : plan.floorParts.at(1)) {
        if (candidate.id == add.newSlatScreenId()) part = &candidate;
    }
    REQUIRE(part);
    const double rise = p.plan.floors[0].ceilingHeight + p.plan.floors[0].slabThickness;
    CHECK(part->prisms[0].bottom == Approx(rise));
    CHECK(part->prisms[0].top == Approx(rise + upper.ceilingHeight));
}

TEST_CASE("a screen reaching past its wall is cut and a gone wall is reported", "[core][slats][parts]")
{
    SlatScreen s = screenOnW1();
    s.start = 3.0;
    s.end = 9.0;
    Id id;
    Project p = projectWithScreen(s, id);
    BuildPlan plan = makeBuildPlan(p, {});
    REQUIRE(partFor(plan, id));
    const auto found = std::find_if(plan.problems.begin(), plan.problems.end(), [&](const BuildProblem& b) { return b.object == id; });
    REQUIRE(found != plan.problems.end());
    CHECK(found->code == "slat_screen_outside_wall");
    CHECK(found->severity == BuildSeverity::Warning);

    p.plan.floors[0].slatScreens[0].start = 5.0;
    p.plan.floors[0].slatScreens[0].end = 6.0;
    plan = makeBuildPlan(p, {});
    CHECK(partFor(plan, id) == nullptr);

    p.plan.floors[0].slatScreens[0].start.reset();
    p.plan.floors[0].slatScreens[0].end.reset();
    p.plan.floors[0].slatScreens[0].wall = "w99";
    plan = makeBuildPlan(p, {});
    CHECK(partFor(plan, id) == nullptr);
    const auto missing = std::find_if(plan.problems.begin(), plan.problems.end(), [&](const BuildProblem& b) { return b.object == id; });
    REQUIRE(missing != plan.problems.end());
    CHECK(missing->code == "slat_screen_wall_missing");
}

TEST_CASE("a screen in front of a window leaves the opening alone", "[core][slats][parts]")
{
    Id id;
    Project p = projectWithScreen(screenOnW1(), id);
    Opening window;
    window.wall = "w1";
    window.offset = 2.0;
    window.type = OpeningType::Window;
    window.width = 1.2;
    window.height = 1.2;
    window.sill = 0.9;
    window.id = "o1";
    p.plan.floors[0].openings.push_back(window);
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partFor(plan, id);
    REQUIRE(part);
    CHECK(part->prisms.size() == 40);
    for (const PartPrism& prism : part->prisms) {
        CHECK(prism.bottom == Approx(0.0));
        CHECK(prism.holes.empty());
    }
}

TEST_CASE("a screen on a curved wall follows it", "[core][slats][parts]")
{
    Id id;
    Project p = projectWithScreen(screenOnW1(), id);
    p.plan.floors[0].walls[0].bulge = -1.0;
    p.plan.floors[0].slatScreens[0].side = WallSide::Left;
    p.plan.floors[0].slatScreens[0].direction = "horizontal";
    p.plan.floors[0].slatScreens[0].top = 1.0;
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partFor(plan, id);
    REQUIRE(part);
    CHECK(part->prisms.size() > 10);
    CHECK(part->collision.size() > 1);
    for (const PartPrism& prism : part->prisms) CHECK(areaOf(prism.outline) > 0.0);
    for (const CollisionPiece& piece : part->collision) CHECK(areaOf(piece.outline) > 0.0);
}

TEST_CASE("a slat screen goes into the job in the parts form", "[core][slats][schema]")
{
    test::TempDir tmp("slat-screen-job");
    Id id;
    Project p = projectWithScreen(screenOnW1(), id);
    const BuildPlan plan = makeBuildPlan(p, {});
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    const Json& floor = job["params"]["floors"][0];
    REQUIRE(floor.contains("parts"));
    REQUIRE(floor["parts"].size() == 1);
    CHECK(floor["parts"][0]["plynth_kind"] == "slat_screen");
    CHECK(floor["parts"][0]["uv"] == "grain");
    CHECK(floor["parts"][0]["collision"].size() == 1);
    nlohmann::json parts = nlohmann::json::object();
    parts["parts"] = nlohmann::json::parse(floor["parts"].dump());
    const std::string problem = test::schemaProblem("blender-job-parts.schema.json", parts);
    INFO(problem);
    CHECK(problem.empty());
}

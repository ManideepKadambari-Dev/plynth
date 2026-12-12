#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/Columns.h>
#include <plynth/core/Pergolas.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/commands/DeleteCommands.h>
#include <plynth/core/commands/PergolaCommands.h>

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

// A pergola over the rectangle from (x, y) that is w wide and d deep, with the defaults.
Pergola pergolaAt(double x, double y, double w, double d)
{
    Pergola p;
    p.outline = {{x, y}, {x + w, y}, {x + w, y + d}, {x, y + d}};
    return p;
}

// A pergola away from every wall of the square: 4 m by 3 m.
Pergola freePergola()
{
    return pergolaAt(6.0, 0.0, 4.0, 3.0);
}

// A pergola whose first edge lies along the south wall of the square.
Pergola wallPergola()
{
    return pergolaAt(0.0, 4.1, 4.0, 2.9);
}

// The square project with a pergola added by a command, and its id.
Project projectWithPergola(const Pergola& pergola, Id& id)
{
    Project p = test::squareProjectWithWalls();
    AddPergolaCommand add("f1", pergola);
    test::requireOk(add.apply(p));
    id = add.newPergolaId();
    return p;
}

// The part of the first floor with an id and a kind. Null when there is none.
const BuildPart* partOf(const BuildPlan& plan, const Id& id)
{
    for (const BuildPart& part : plan.floorParts.at(0)) {
        if (part.id == id && part.kind == "pergola") return &part;
    }
    return nullptr;
}

// Whether the build plan lists a problem with this code about an object.
bool hasProblem(const BuildPlan& plan, const std::string& code, const Id& object)
{
    return std::any_of(plan.problems.begin(), plan.problems.end(),
                       [&](const BuildProblem& p) { return p.code == code && p.object == object; });
}

}

TEST_CASE("the Pergola contract accepts a default object", "[core][pergolas]")
{
    CHECK(checkPergolaValues(Pergola{}, "/test").ok());
}

TEST_CASE("pergola values are checked", "[core][pergolas]")
{
    const auto refused = [](const auto& change) {
        Pergola p = freePergola();
        change(p);
        return checkPergolaValues(p, "/p").code == ErrorCode::InvalidValue;
    };
    CHECK(checkPergolaValues(freePergola(), "/p").ok());
    CHECK(refused([](Pergola& p) { p.height = 0.5; }));
    CHECK(refused([](Pergola& p) { p.height = 20.0; }));
    CHECK(refused([](Pergola& p) { p.postShape = "spiral"; }));
    CHECK(refused([](Pergola& p) { p.postWidth = 5.0; }));
    CHECK(refused([](Pergola& p) { p.postSpacing = 0.1; }));
    CHECK(refused([](Pergola& p) { p.beamDepth = 0.0; }));
    CHECK(refused([](Pergola& p) { p.beamWidth = 3.0; }));
    CHECK(refused([](Pergola& p) { p.rafterDepth = 0.0; }));
    CHECK(refused([](Pergola& p) { p.rafterWidth = 0.6; }));
    CHECK(refused([](Pergola& p) { p.rafterSpacing = 0.03; }));
    CHECK(refused([](Pergola& p) { p.rafterWidth = 0.2; p.rafterSpacing = 0.2; }));
    CHECK(refused([](Pergola& p) { p.slatSpacing = -1.0; }));
    CHECK(refused([](Pergola& p) { p.slatSpacing = 0.01; }));
    CHECK(refused([](Pergola& p) { p.direction = std::nan(""); }));
    CHECK(refused([](Pergola& p) { p.material = "bad name!"; }));
    CHECK(refused([](Pergola& p) { p.postMaterial = "bad name!"; }));
    CHECK(refused([](Pergola& p) { p.outline[1].x = std::nan(""); }));
    const Status s = checkPergolaValues([] { Pergola p; p.height = 99.0; return p; }(), "/floors/0/pergolas/2");
    CHECK(s.where == "/floors/0/pergolas/2/height");
}

TEST_CASE("a pergola on a floor needs a sound outline", "[core][pergolas]")
{
    const Floor floor = test::squareFloorWithWalls();
    CHECK(checkPergola(freePergola(), floor).ok());
    CHECK(checkPergola(Pergola{}, floor).code == ErrorCode::InvalidValue);

    Pergola two = freePergola();
    two.outline.resize(2);
    CHECK(checkPergola(two, floor).code == ErrorCode::InvalidValue);

    Pergola bowtie = freePergola();
    bowtie.outline = {{6.0, 0.0}, {10.0, 3.0}, {10.0, 0.0}, {6.0, 3.0}};
    CHECK(checkPergola(bowtie, floor).code == ErrorCode::InvalidValue);

    Pergola flat = freePergola();
    flat.outline = {{6.0, 0.0}, {10.0, 0.0}, {12.0, 0.0}};
    CHECK(checkPergola(flat, floor).code == ErrorCode::InvalidValue);

    Pergola huge = pergolaAt(6.0, 0.0, 50.0, 50.0);
    huge.rafterSpacing = 0.1;
    CHECK(checkPergola(huge, floor).code == ErrorCode::InvalidValue);
}

TEST_CASE("the rafters run across the longest edge unless a direction is set", "[core][pergolas]")
{
    Pergola p = freePergola();
    CHECK(pergolaDirection(p) == Approx(90.0));
    p.outline = {{0.0, 0.0}, {3.0, 0.0}, {3.0, 4.0}, {0.0, 4.0}};
    CHECK(pergolaDirection(p) == Approx(0.0).margin(1e-9));
    p.direction = 30.0;
    CHECK(pergolaDirection(p) == Approx(30.0));
    p.direction = -30.0;
    CHECK(pergolaDirection(p) == Approx(150.0));
    p.direction = 210.0;
    CHECK(pergolaDirection(p) == Approx(30.0));
}

TEST_CASE("a free standing pergola has posts at the corners and along long edges", "[core][pergolas]")
{
    const Project project = test::squareProjectWithWalls();
    const Floor& floor = project.plan.floors[0];
    Pergola p = freePergola();
    p.id = "pg9";
    p.postShape = "round";
    p.postWidth = 0.2;
    p.postMaterial = "oak";
    const std::vector<Column> posts = pergolaPosts(project.plan, floor, p);
    REQUIRE(posts.size() == 6);
    CHECK(posts[0].id == "pg9_p1");
    CHECK(posts[0].x == Approx(6.0));
    CHECK(posts[0].y == Approx(0.0).margin(1e-9));
    CHECK(posts[1].x == Approx(8.0));
    CHECK(posts[1].y == Approx(0.0).margin(1e-9));
    for (const Column& post : posts) {
        CHECK(post.shape == "round");
        CHECK(post.width == Approx(0.2));
        CHECK(post.material == std::optional<std::string>("oak"));
    }
    const std::vector<bool> ledgers = pergolaWallEdges(floor, p);
    REQUIRE(ledgers.size() == 4);
    CHECK(std::none_of(ledgers.begin(), ledgers.end(), [](bool b) { return b; }));

    p.postSpacing = 1.0;
    CHECK(pergolaPosts(project.plan, floor, p).size() == 4 + 3 + 2 + 3 + 2);
}

TEST_CASE("an edge along a wall is a ledger and gets no posts", "[core][pergolas]")
{
    const Project project = test::squareProjectWithWalls();
    const Floor& floor = project.plan.floors[0];
    Pergola p = wallPergola();
    p.id = "pg1";
    const std::vector<bool> ledgers = pergolaWallEdges(floor, p);
    REQUIRE(ledgers.size() == 4);
    CHECK(ledgers[0]);
    CHECK_FALSE(ledgers[1]);
    CHECK_FALSE(ledgers[2]);
    CHECK_FALSE(ledgers[3]);
    const std::vector<Column> posts = pergolaPosts(project.plan, floor, p);
    REQUIRE(posts.size() == 5);
    CHECK(std::count_if(posts.begin(), posts.end(), [](const Column& c) { return c.y < 4.2; }) == 2);
    CHECK(std::count_if(posts.begin(), posts.end(), [](const Column& c) { return c.y > 4.2; }) == 3);
}

TEST_CASE("rafters and battens are spread evenly and cut to the outline", "[core][pergolas]")
{
    Pergola p = freePergola();
    const std::vector<PergolaLine> rafters = pergolaRafters(p);
    REQUIRE(rafters.size() == 10);
    for (const PergolaLine& r : rafters) {
        CHECK(std::hypot(r.to.x - r.from.x, r.to.y - r.from.y) == Approx(3.0).margin(1e-6));
        CHECK(r.from.x == Approx(r.to.x).margin(1e-6));
        CHECK(r.from.x > 6.0);
        CHECK(r.from.x < 10.0);
    }
    CHECK(std::min_element(rafters.begin(), rafters.end(), [](const PergolaLine& a, const PergolaLine& b) { return a.from.x < b.from.x; })->from.x == Approx(6.2).margin(1e-6));
    CHECK(pergolaBattens(p).empty());

    p.slatSpacing = 0.2;
    const std::vector<PergolaLine> battens = pergolaBattens(p);
    REQUIRE(battens.size() == 12);
    CHECK(std::hypot(battens[0].to.x - battens[0].from.x, battens[0].to.y - battens[0].from.y) == Approx(4.0).margin(1e-6));

    Pergola ell;
    ell.outline = {{0.0, 0.0}, {4.0, 0.0}, {4.0, 1.0}, {1.0, 1.0}, {1.0, 3.0}, {0.0, 3.0}};
    ell.direction = 0.0;
    ell.rafterSpacing = 0.5;
    double total = 0.0;
    for (const PergolaLine& r : pergolaRafters(ell)) total += std::hypot(r.to.x - r.from.x, r.to.y - r.from.y);
    CHECK(total == Approx(12.0).margin(1e-6));
}

TEST_CASE("adding a pergola gives it an id and undoes", "[commands][pergolas]")
{
    Project p = test::squareProjectWithWalls();
    const Project before = p;
    Pergola pergola = freePergola();
    pergola.id = "ignored";
    AddPergolaCommand add("f1", pergola);
    CHECK(add.name() == "Add pergola");
    CHECK(add.changes() == Change::Outdoor);
    CHECK(add.floorId() == "f1");
    test::requireOk(add.apply(p));
    test::requirePlanValid(p.plan);
    REQUIRE(p.plan.floors[0].pergolas.size() == 1);
    CHECK(p.plan.floors[0].pergolas[0].id == add.newPergolaId());
    CHECK(p.plan.floors[0].pergolas[0].id.rfind("pg", 0) == 0);
    const Project after = p;
    add.undo(p);
    CHECK(p == before);
    test::requireOk(add.apply(p));
    CHECK(p == after);
}

TEST_CASE("adding a pergola refuses an unknown floor and bad values", "[commands][pergolas]")
{
    Project p = test::squareProjectWithWalls();
    const Project before = p;
    AddPergolaCommand nowhere("f9", freePergola());
    CHECK(nowhere.apply(p).code == ErrorCode::NotFound);
    Pergola bad = freePergola();
    bad.height = 0.1;
    AddPergolaCommand low("f1", bad);
    CHECK(low.apply(p).code == ErrorCode::InvalidValue);
    AddPergolaCommand empty("f1", Pergola{});
    CHECK(empty.apply(p).code == ErrorCode::InvalidValue);
    CHECK(p == before);
}

TEST_CASE("changing and removing a pergola undo", "[commands][pergolas]")
{
    Id id;
    Project p = projectWithPergola(freePergola(), id);
    const Project before = p;

    Pergola values = pergolaAt(6.0, 0.0, 5.0, 3.0);
    values.height = 2.8;
    values.slatSpacing = 0.25;
    SetPergolaCommand set(id, values);
    CHECK(set.name() == "Change pergola");
    test::requireOk(set.apply(p));
    const Pergola* changed = findPergola(p.plan.floors[0], id);
    REQUIRE(changed);
    CHECK(changed->id == id);
    CHECK(changed->height == Approx(2.8));
    CHECK(changed->outline[1].x == Approx(11.0));
    set.undo(p);
    CHECK(p == before);

    Pergola bad = freePergola();
    bad.postShape = "spiral";
    SetPergolaCommand refused(id, bad);
    CHECK(refused.apply(p).code == ErrorCode::InvalidValue);
    CHECK(SetPergolaCommand("pg99", values).apply(p).code == ErrorCode::NotFound);
    CHECK(p == before);

    RemovePergolaCommand remove(id);
    test::requireOk(remove.apply(p));
    CHECK(p.plan.floors[0].pergolas.empty());
    remove.undo(p);
    CHECK(p == before);
    CHECK(RemovePergolaCommand("pg99").apply(p).code == ErrorCode::NotFound);
}

TEST_CASE("pergola changes of one drag merge into one step", "[commands][pergolas]")
{
    Id id;
    Project p = projectWithPergola(freePergola(), id);
    const Project before = p;
    Pergola first = freePergola();
    first.height = 2.7;
    Pergola second = freePergola();
    second.height = 2.9;
    SetPergolaCommand a(id, first, 7);
    SetPergolaCommand b(id, second, 7);
    SetPergolaCommand other(id, second, 8);
    test::requireOk(a.apply(p));
    test::requireOk(b.apply(p));
    CHECK(a.mergeWith(b));
    CHECK_FALSE(a.mergeWith(other));
    CHECK(findPergola(p.plan.floors[0], id)->height == Approx(2.9));
    a.undo(p);
    CHECK(p == before);
}

TEST_CASE("deleting by id removes a pergola", "[commands][pergolas]")
{
    Id id;
    Project p = projectWithPergola(freePergola(), id);
    const Project before = p;
    const std::vector<Id> alone = {id};
    DeleteBuild one = makeDeleteCommand(p.plan, alone);
    test::requireOk(one.status);
    REQUIRE(one.command);
    test::requireOk(one.command->apply(p));
    CHECK(p.plan.floors[0].pergolas.empty());
    one.command->undo(p);
    CHECK(p == before);
}

TEST_CASE("the build makes posts, beams and rafters of a pergola", "[core][pergolas]")
{
    Id id;
    Project p = projectWithPergola(freePergola(), id);
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partOf(plan, id);
    REQUIRE(part);
    CHECK(part->object == "f1_" + id + "_Pergola");
    CHECK(part->kind == "pergola");

    CHECK(part->prisms.size() == 6 + 4 + 10);
    CHECK(part->collision.size() == 6 + 4);
    const double elevation = 0.0;
    double highest = -1.0;
    double beamBottom = 1e9;
    for (const PartPrism& prism : part->prisms) {
        highest = std::max(highest, prism.top);
        beamBottom = std::min(beamBottom, prism.bottom);
        CHECK(prism.outline.size() >= 4);
    }
    CHECK(beamBottom == Approx(elevation));
    CHECK(highest == Approx(elevation + 2.6 + 0.2 + 0.15));
    const auto beams = std::count_if(part->prisms.begin(), part->prisms.end(),
                                     [](const PartPrism& prism) { return prism.bottom == Approx(2.6); });
    CHECK(beams == 4);
    const auto posts = std::count_if(part->prisms.begin(), part->prisms.end(),
                                     [](const PartPrism& prism) { return prism.top == Approx(2.6) && prism.bottom == Approx(0.0); });
    CHECK(posts == 6);
    CHECK_FALSE(hasProblem(plan, "pergola_outline_invalid", id));
}

TEST_CASE("a pergola on a wall has no posts on the ledger edge", "[core][pergolas]")
{
    Id id;
    Project p = projectWithPergola(wallPergola(), id);
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partOf(plan, id);
    REQUIRE(part);
    CHECK(part->collision.size() == 5 + 4);
    int postsAlongWall = 0;
    for (const PartPrism& prism : part->prisms) {
        if (!(prism.bottom == Approx(0.0))) continue;
        double x = 0.0;
        double y = 0.0;
        for (const Vec2& point : prism.outline) {
            x += point.x / static_cast<double>(prism.outline.size());
            y += point.y / static_cast<double>(prism.outline.size());
        }
        if (std::fabs(y) < 4.3 && x > 0.5 && x < 3.5) ++postsAlongWall;
    }
    CHECK(postsAlongWall == 0);
}

TEST_CASE("battens add a layer on top of the rafters", "[core][pergolas]")
{
    Pergola with = freePergola();
    with.slatSpacing = 0.2;
    Id id;
    Project p = projectWithPergola(with, id);
    const BuildPlan builtPlan = makeBuildPlan(p, {});
    const BuildPart* part = partOf(builtPlan, id);
    REQUIRE(part);
    CHECK(part->prisms.size() == 6 + 4 + 10 + 12);
    double highest = 0.0;
    for (const PartPrism& prism : part->prisms) highest = std::max(highest, prism.top);
    CHECK(highest == Approx(2.6 + 0.2 + 0.15 + 0.05));
}

TEST_CASE("the posts of a pergola take their own material and the beams' look otherwise", "[core][pergolas]")
{
    Id id;
    Project p = projectWithPergola(freePergola(), id);
    const BuildPlan plainPlan = makeBuildPlan(p, {});
    const BuildPart* plain = partOf(plainPlan, id);
    REQUIRE(plain);
    for (const PartPrism& prism : plain->prisms) CHECK(prism.slot == plain->prisms[0].slot);

    Pergola own = freePergola();
    own.postMaterial = "steel";
    Id otherId;
    Project q = projectWithPergola(own, otherId);
    const BuildPlan mixedPlan = makeBuildPlan(q, {});
    const BuildPart* mixed = partOf(mixedPlan, otherId);
    REQUIRE(mixed);
    std::vector<std::string> slots;
    for (const PartPrism& prism : mixed->prisms) {
        if (std::find(slots.begin(), slots.end(), prism.slot) == slots.end()) slots.push_back(prism.slot);
    }
    CHECK(slots.size() == 2);
}

TEST_CASE("a pergola the build cannot make is reported and left out", "[core][pergolas]")
{
    Project p = test::squareProjectWithWalls();
    Pergola bowtie = freePergola();
    bowtie.id = "pg1";
    bowtie.outline = {{6.0, 0.0}, {10.0, 3.0}, {10.0, 0.0}, {6.0, 3.0}};
    p.plan.floors[0].pergolas.push_back(bowtie);
    Pergola empty;
    empty.id = "pg2";
    p.plan.floors[0].pergolas.push_back(empty);
    const BuildPlan plan = makeBuildPlan(p, {});
    CHECK(hasProblem(plan, "pergola_outline_invalid", "pg1"));
    CHECK(hasProblem(plan, "pergola_outline_invalid", "pg2"));
    CHECK(partOf(plan, "pg1") == nullptr);
    CHECK(partOf(plan, "pg2") == nullptr);

    for (const BuildProblem& problem : plan.problems) {
        if (problem.code == "pergola_outline_invalid") CHECK(problem.severity == BuildSeverity::Error);
    }
}

TEST_CASE("a plan without pergolas builds no pergola part", "[core][pergolas]")
{
    const Project p = test::squareProjectWithWalls();
    const BuildPlan plan = makeBuildPlan(p, {});
    for (const BuildPart& part : plan.floorParts.at(0)) CHECK(part.kind != "pergola");
    CHECK(pergolaProblems(p.plan.floors[0]).empty());
}

TEST_CASE("pergolas are written to plan.json and read back", "[core][pergolas][json]")
{
    Pergola own = freePergola();
    own.direction = 45.0;
    own.slatSpacing = 0.3;
    own.material = "oak";
    own.postMaterial = "steel";
    own.postShape = "round";
    Id id;
    Project p = projectWithPergola(own, id);
    const Json json = planToJson(p.plan);
    REQUIRE(json["floors"][0].contains("pergolas"));
    CHECK(json["floors"][0]["pergolas"][0]["post_shape"] == "round");
    CHECK(test::schemaProblem("plan.schema.json", nlohmann::json::parse(json.dump())).empty());
    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(read.plan == p.plan);

    const Project plain = test::squareProjectWithWalls();
    CHECK_FALSE(planToJson(plain.plan)["floors"][0].contains("pergolas"));

    Json bad = json;
    bad["floors"][0]["pergolas"][0]["post_shape"] = "spiral";
    CHECK_FALSE(planFromJson(bad).status.ok());
}

TEST_CASE("a pergola covering is slats or glass", "[core][pergolas]")
{
    Pergola p = freePergola();
    p.covering = "slats";
    CHECK(checkPergolaValues(p, "/p").ok());
    p.covering = "glass";
    CHECK(checkPergolaValues(p, "/p").ok());
    p.covering = "thatch";
    const Status refused = checkPergolaValues(p, "/p");
    CHECK(refused.code == ErrorCode::InvalidValue);
    CHECK(refused.where == "/p/covering");
}

TEST_CASE("slats as a covering lay battens at a default gap", "[core][pergolas]")
{
    Pergola p = freePergola();
    p.covering = "slats";
    CHECK(pergolaBattens(p).size() == 30);
    p.slatSpacing = 0.2;
    CHECK(pergolaBattens(p).size() == 12);
    p.slatSpacing = 0.0;
    p.covering = std::nullopt;
    CHECK(pergolaBattens(p).empty());
}

TEST_CASE("a glass covering is one pane on the rafters in the glass slot", "[core][pergolas]")
{
    Pergola glass = freePergola();
    glass.covering = "glass";
    glass.slatSpacing = 0.3;
    Id id;
    Project p = projectWithPergola(glass, id);
    CHECK(pergolaBattens(glass).empty());
    const BuildPlan glassPlan = makeBuildPlan(p, {});
    const BuildPart* part = partOf(glassPlan, id);
    REQUIRE(part);
    CHECK(part->prisms.size() == 6 + 4 + 10 + 1);
    const PartPrism& pane = part->prisms.back();
    CHECK(pane.bottom == Approx(2.6 + 0.2 + 0.15));
    CHECK(pane.top == Approx(2.6 + 0.2 + 0.15 + kPergolaGlassThickness));
    CHECK(pane.outline.size() == 4);
    CHECK(pane.slot != part->prisms[0].slot);
    CHECK(part->collision.size() == 6 + 4);
}

TEST_CASE("the covering is written only when set and read back", "[core][pergolas][json]")
{
    Id plainId;
    Project plain = projectWithPergola(freePergola(), plainId);
    CHECK_FALSE(planToJson(plain.plan)["floors"][0]["pergolas"][0].contains("covering"));

    Pergola glass = freePergola();
    glass.covering = "glass";
    Id id;
    Project p = projectWithPergola(glass, id);
    const Json json = planToJson(p.plan);
    CHECK(json["floors"][0]["pergolas"][0]["covering"] == "glass");
    CHECK(test::schemaProblem("plan.schema.json", nlohmann::json::parse(json.dump())).empty());
    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(read.plan == p.plan);

    Json bad = json;
    bad["floors"][0]["pergolas"][0]["covering"] = "thatch";
    CHECK_FALSE(planFromJson(bad).status.ok());
}

TEST_CASE("the beams of a pergola meet at its corners without overlapping", "[core][pergolas][roof246]")
{
    for (const bool lShape : {false, true}) {
        Pergola pergola = freePergola();
        if (lShape) pergola.outline = {{6.0, 0.0}, {10.0, 0.0}, {10.0, 1.5}, {8.0, 1.5}, {8.0, 3.0}, {6.0, 3.0}};
        Id id;
        Project p = projectWithPergola(pergola, id);
        const BuildPlan plan = makeBuildPlan(p, {});
        const BuildPart* part = partOf(plan, id);
        REQUIRE(part);
        const double w = pergola.beamWidth;
        double beamArea = 0.0;
        std::size_t beams = 0;
        for (const PartPrism& prism : part->prisms) {
            if (!(prism.bottom == Approx(pergola.height)) || !(prism.top == Approx(pergola.height + pergola.beamDepth))) continue;
            beamArea += std::fabs(signedArea(prism.outline));
            ++beams;
        }
        CHECK(beams == pergola.outline.size());
        // Mitred beams make one band w wide along the outline's middle line; with a square end beyond each corner they
        // would be larger by the overlap.
        double perimeter = 0.0;
        for (std::size_t i = 0; i < pergola.outline.size(); ++i) {
            const PlanXY& a = pergola.outline[i];
            const PlanXY& b = pergola.outline[(i + 1) % pergola.outline.size()];
            perimeter += std::hypot(b.x - a.x, b.y - a.y);
        }
        CHECK(beamArea == Approx(perimeter * w).margin(1e-6));
    }
}

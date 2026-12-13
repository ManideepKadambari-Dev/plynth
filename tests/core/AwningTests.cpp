#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/Awnings.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/CommandStack.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/commands/AwningCommands.h>
#include <plynth/core/commands/DeleteCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <tuple>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// An awning on the outer (left) face of the wall w1 of the square, with the defaults.
Awning awningOnW1()
{
    Awning a;
    a.wall = "w1";
    a.side = WallSide::Left;
    return a;
}

// The square project with one awning added by a command, and that awning's id.
Project projectWithAwning(const Awning& awning, Id& id)
{
    Project p = test::squareProjectWithWalls();
    AddAwningCommand add("f1", awning);
    test::requireOk(add.apply(p));
    id = add.newAwningId();
    return p;
}

// The part the first floor got for an awning. Null when there is none.
const BuildPart* partFor(const BuildPlan& plan, const Id& id)
{
    for (const BuildPart& part : plan.floorParts.at(0)) {
        if (part.id == id) return &part;
    }
    return nullptr;
}

// A vertex rounded to a micrometre so that equal points compare equal.
using Key = std::tuple<long long, long long, long long>;
Key keyOf(const Vec3& p)
{
    const auto r = [](double v) { return static_cast<long long>(std::llround(v * 1e6)); };
    return {r(p.x), r(p.y), r(p.z)};
}

// Says whether the faces form closed solids facing outward: every edge is used once each way, and the volume
// they enclose is positive. volume gets that volume.
bool closed(const BuildPart& part, double& volume)
{
    std::map<std::pair<Key, Key>, int> edges;
    volume = 0.0;
    for (const PartFace& face : part.faces) {
        const std::size_t n = face.outline.size();
        for (std::size_t i = 0; i < n; ++i) {
            ++edges[{keyOf(face.outline[i]), keyOf(face.outline[(i + 1) % n])}];
        }
        for (std::size_t i = 1; i + 1 < n; ++i) {
            const Vec3& a = face.outline[0];
            const Vec3& b = face.outline[i];
            const Vec3& c = face.outline[i + 1];
            volume += (a.x * (b.y * c.z - b.z * c.y) - a.y * (b.x * c.z - b.z * c.x) + a.z * (b.x * c.y - b.y * c.x)) / 6.0;
        }
    }
    for (const auto& [edge, count] : edges) {
        const auto back = edges.find({edge.second, edge.first});
        if (back == edges.end() || back->second != count) return false;
    }
    return volume > 0.0;
}

// The smallest and largest of one coordinate over every face of a part.
std::pair<double, double> range(const BuildPart& part, double Vec3::*axis)
{
    double low = 1e300;
    double high = -1e300;
    for (const PartFace& face : part.faces) {
        for (const Vec3& p : face.outline) {
            low = std::min(low, p.*axis);
            high = std::max(high, p.*axis);
        }
    }
    return {low, high};
}

}

TEST_CASE("the built-in awning styles are registered", "[core][awning]")
{
    for (const char* id : {"sloped", "box", "dome"}) {
        const AwningStyle* style = findAwningStyle(id);
        REQUIRE(style);
        CHECK_FALSE(std::string(style->name()).empty());
        CHECK_FALSE(style->pieces(awningOnW1()).empty());
    }
    CHECK(findAwningStyle("spinning") == nullptr);
    const std::vector<const AwningStyle*> all = allAwningStyles();
    CHECK(std::is_sorted(all.begin(), all.end(), [](const AwningStyle* a, const AwningStyle* b) { return a->id() < b->id(); }));
    CHECK_FALSE(registerAwningStyle(nullptr));
    class Copy final : public AwningStyle {
    public:
        explicit Copy(std::string_view id) : id_(id) {}
        std::string_view id() const override { return id_; }
        std::string_view name() const override { return "Copy"; }
        std::vector<AwningPiece> pieces(const Awning&) const override { return {}; }

    private:
        std::string id_;
    };
    CHECK_FALSE(registerAwningStyle(std::make_unique<Copy>("sloped")));
    CHECK_FALSE(registerAwningStyle(std::make_unique<Copy>("Bad-Id")));
    CHECK(allAwningStyles().size() == all.size());
}

TEST_CASE("awning values are checked", "[core][awning]")
{
    CHECK(checkAwning(awningOnW1()).ok());
    const auto refused = [](auto change) {
        Awning a = awningOnW1();
        change(a);
        return checkAwning(a).code == ErrorCode::InvalidValue;
    };
    CHECK(refused([](Awning& a) { a.height = 0.2; }));
    CHECK(refused([](Awning& a) { a.height = 30.0; }));
    CHECK(refused([](Awning& a) { a.projection = 0.0; }));
    CHECK(refused([](Awning& a) { a.projection = 6.0; }));
    CHECK(refused([](Awning& a) { a.pitch = -1.0; }));
    CHECK(refused([](Awning& a) { a.pitch = 80.0; }));
    CHECK(refused([](Awning& a) { a.valance = 2.0; }));
    CHECK(refused([](Awning& a) { a.start = 2.0; a.end = 1.0; }));
    CHECK(refused([](Awning& a) { a.start = -1.0; }));
    CHECK(refused([](Awning& a) { a.style = "Bad Style"; }));
    CHECK(refused([](Awning& a) { a.material = "bad name!"; }));
    CHECK(refused([](Awning& a) { a.frameMaterial = "bad name!"; }));
    CHECK(refused([](Awning& a) { a.height = std::nan(""); }));
}

TEST_CASE("adding an awning gives it an id and undoes", "[commands][awning]")
{
    Project p = test::squareProjectWithWalls();
    const Project before = p;
    Awning a = awningOnW1();
    a.id = "ignored";
    AddAwningCommand add("f1", a);
    CHECK(add.name() == "Add awning");
    CHECK(add.changes() == Change::Outdoor);
    CHECK(add.floorId() == "f1");
    test::requireOk(add.apply(p));
    test::requirePlanValid(p.plan);
    REQUIRE(p.plan.floors[0].awnings.size() == 1);
    CHECK(p.plan.floors[0].awnings[0].id == add.newAwningId());
    CHECK(p.plan.floors[0].awnings[0].id.rfind("aw", 0) == 0);
    const Project after = p;
    add.undo(p);
    CHECK(p == before);
    test::requireOk(add.apply(p));
    CHECK(p == after);
}

TEST_CASE("adding an awning refuses an unknown floor, wall, style and bad values", "[commands][awning]")
{
    Project p = test::squareProjectWithWalls();
    const Project before = p;
    CHECK(AddAwningCommand("f9", awningOnW1()).apply(p).code == ErrorCode::NotFound);
    Awning noWall = awningOnW1();
    noWall.wall = "w99";
    CHECK(AddAwningCommand("f1", noWall).apply(p).code == ErrorCode::NotFound);
    Awning bad = awningOnW1();
    bad.projection = 9.0;
    CHECK(AddAwningCommand("f1", bad).apply(p).code == ErrorCode::InvalidValue);
    Awning unknown = awningOnW1();
    unknown.style = "spinning";
    CHECK(AddAwningCommand("f1", unknown).apply(p).code == ErrorCode::InvalidValue);
    CHECK(p == before);
}

TEST_CASE("changing and removing an awning undo", "[commands][awning]")
{
    Id id;
    Project p = projectWithAwning(awningOnW1(), id);
    const Project before = p;

    Awning values = awningOnW1();
    values.wall = "w2";
    values.style = "box";
    values.projection = 2.0;
    values.material = "oak_planks";
    SetAwningCommand set(id, values);
    test::requireOk(set.apply(p));
    const Awning* changed = findAwning(p.plan.floors[0], id);
    REQUIRE(changed);
    CHECK(changed->id == id);
    CHECK(changed->style == "box");
    CHECK(changed->projection == 2.0);
    set.undo(p);
    CHECK(p == before);

    CHECK(SetAwningCommand("aw_none", awningOnW1()).apply(p).code == ErrorCode::NotFound);
    Awning otherWall = awningOnW1();
    otherWall.wall = "w99";
    CHECK(SetAwningCommand(id, otherWall).apply(p).code == ErrorCode::NotFound);
    CHECK(p == before);

    RemoveAwningCommand remove(id);
    test::requireOk(remove.apply(p));
    CHECK(p.plan.floors[0].awnings.empty());
    remove.undo(p);
    CHECK(p == before);
    CHECK(RemoveAwningCommand("aw_none").apply(p).code == ErrorCode::NotFound);
}

TEST_CASE("deleting a wall takes its awning with it, and an awning can be deleted alone", "[commands][awning]")
{
    Id id;
    Project p = projectWithAwning(awningOnW1(), id);
    const Project before = p;
    const std::vector<Id> alone = {id};
    DeleteBuild one = makeDeleteCommand(p.plan, alone);
    test::requireOk(one.status);
    CHECK(one.removes.awnings == std::vector<Id>{id});
    test::requireOk(one.command->apply(p));
    CHECK(p.plan.floors[0].awnings.empty());
    one.command->undo(p);
    CHECK(p == before);

    const std::vector<Id> wall = {"w1"};
    DeleteBuild withWall = makeDeleteCommand(p.plan, wall);
    test::requireOk(withWall.status);
    CHECK(withWall.removes.awnings == std::vector<Id>{id});
    test::requireOk(withWall.command->apply(p));
    CHECK(p.plan.floors[0].awnings.empty());
    withWall.command->undo(p);
    CHECK(p == before);
}

TEST_CASE("awnings round trip through the plan file and fit the schema", "[core][awning][schema]")
{
    Awning a = awningOnW1();
    a.start = 0.5;
    a.end = 3.0;
    a.height = 2.8;
    a.projection = 1.6;
    a.pitch = 30.0;
    a.valance = 0.3;
    a.style = "dome";
    a.material = "oak_planks";
    a.frameMaterial = "oak_planks";
    Id id;
    Project p = projectWithAwning(a, id);
    const Json json = planToJson(p.plan);
    REQUIRE(json["floors"][0].contains("awnings"));
    CHECK(test::schemaProblem("plan.schema.json", nlohmann::json::parse(json.dump())).empty());
    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(read.plan == p.plan);
    CHECK_FALSE(planToJson(test::squareProjectWithWalls().plan)["floors"][0].contains("awnings"));

    Json bad = planToJson(p.plan);
    bad["floors"][0]["awnings"][0]["projection"] = 9.0;
    CHECK_FALSE(planFromJson(bad).status.ok());
}

TEST_CASE("every style builds closed solids that face outward in front of the wall", "[core][awning][parts]")
{
    for (const char* style : {"sloped", "box", "dome"}) {
        for (double valance : {0.0, 0.25}) {
            INFO(style << " valance " << valance);
            Awning a = awningOnW1();
            a.style = style;
            a.valance = valance;
            Id id;
            Project p = projectWithAwning(a, id);
            const BuildPlan plan = makeBuildPlan(p, {});
            const BuildPart* part = partFor(plan, id);
            REQUIRE(part);
            CHECK(part->object == "f1_" + id + "_Awning");
            CHECK(part->kind == "awning");
            CHECK_FALSE(part->bevel);
            CHECK(part->collision.empty());
            double volume = 0.0;
            CHECK(closed(*part, volume));
            CHECK(volume > 0.0);
            const auto [y0, y1] = range(*part, &Vec3::y);
            CHECK(y0 >= 0.1 - 1e-6);
            CHECK(y1 == Approx(0.1 + a.projection));
            const auto [x0, x1] = range(*part, &Vec3::x);
            CHECK(x0 == Approx(0.0).margin(1e-6));
            CHECK(x1 == Approx(4.0));
            const auto [z0, z1] = range(*part, &Vec3::z);
            CHECK(z0 < a.height);
            CHECK(z1 >= a.height - 1e-6);
            CHECK(z1 <= a.height + 0.05);
            CHECK(std::none_of(plan.problems.begin(), plan.problems.end(), [&](const BuildProblem& b) { return b.object == id; }));
        }
    }
}

TEST_CASE("the sloped style falls by its pitch and a range limits the awning", "[core][awning][parts]")
{
    Awning a = awningOnW1();
    a.pitch = 45.0;
    a.projection = 1.0;
    a.valance = 0.0;
    a.height = 3.0;
    a.start = 1.0;
    a.end = 2.0;
    Id id;
    Project p = projectWithAwning(a, id);
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partFor(plan, id);
    REQUIRE(part);
    const auto [x0, x1] = range(*part, &Vec3::x);
    CHECK(x0 == Approx(1.0));
    CHECK(x1 == Approx(2.0));
    double low = 1e300;
    for (const PartFace& face : part->faces) {
        for (const Vec3& v : face.outline) {
            if (v.y > 0.1 + 0.99) low = std::min(low, v.z);
        }
    }
    CHECK(low < 2.1);
    CHECK(low > 1.8);
}

TEST_CASE("the right side puts the awning on the room side", "[core][awning][parts]")
{
    Awning a = awningOnW1();
    a.side = WallSide::Right;
    Id id;
    Project p = projectWithAwning(a, id);
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partFor(plan, id);
    REQUIRE(part);
    const auto [y0, y1] = range(*part, &Vec3::y);
    CHECK(y1 <= -0.1 + 1e-6);
    CHECK(y0 == Approx(-0.1 - a.projection));
}

TEST_CASE("fabric and frame faces use two slots", "[core][awning][parts]")
{
    Awning a = awningOnW1();
    a.material = "oak_planks";
    Id id;
    Project p = projectWithAwning(a, id);
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partFor(plan, id);
    REQUIRE(part);
    std::vector<std::string> slots;
    for (const PartFace& face : part->faces) {
        if (std::find(slots.begin(), slots.end(), face.slot) == slots.end()) slots.push_back(face.slot);
    }
    CHECK(slots.size() == 2);
}

TEST_CASE("an awning on a curved wall follows it in closed runs", "[core][awning][parts]")
{
    Project p = test::squareProjectWithWalls();
    p.plan.floors[0].walls[0].bulge = 0.6;
    AddAwningCommand add("f1", awningOnW1());
    test::requireOk(add.apply(p));
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partFor(plan, add.newAwningId());
    REQUIRE(part);
    CHECK(part->faces.size() > 20);
    double volume = 0.0;
    CHECK(closed(*part, volume));
}

TEST_CASE("an awning whose wall is gone or range is outside is reported", "[core][awning][parts]")
{
    Awning a = awningOnW1();
    a.start = 3.0;
    a.end = 9.0;
    Id id;
    Project p = projectWithAwning(a, id);
    BuildPlan plan = makeBuildPlan(p, {});
    CHECK(partFor(plan, id));
    const auto has = [&](const char* code) {
        return std::any_of(plan.problems.begin(), plan.problems.end(),
                           [&](const BuildProblem& b) { return b.code == code && b.object == id && b.severity == BuildSeverity::Warning; });
    };
    CHECK(has("awning_outside_wall"));
    const auto [x0, x1] = range(*partFor(plan, id), &Vec3::x);
    CHECK(x0 == Approx(3.0));
    CHECK(x1 == Approx(4.0));

    p.plan.floors[0].awnings[0].start = 5.0;
    p.plan.floors[0].awnings[0].end = 6.0;
    plan = makeBuildPlan(p, {});
    CHECK(partFor(plan, id) == nullptr);
    CHECK(has("awning_outside_wall"));

    p = projectWithAwning(awningOnW1(), id);
    p.plan.floors[0].awnings[0].wall = "w99";
    plan = makeBuildPlan(p, {});
    CHECK(partFor(plan, id) == nullptr);
    CHECK(has("awning_wall_missing"));

    p = projectWithAwning(awningOnW1(), id);
    p.plan.floors[0].awnings[0].style = "spinning";
    plan = makeBuildPlan(p, {});
    CHECK(partFor(plan, id));
    CHECK(has("awning_style_unknown"));
}

TEST_CASE("an awning goes into the build job and fits the job schema", "[core][awning][schema]")
{
    Id id;
    Awning a = awningOnW1();
    a.material = "oak_planks";
    Project p = projectWithAwning(a, id);
    const BuildPlan plan = makeBuildPlan(p, {});
    test::TempDir tmp("awning-job");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    const Json& parts = job["params"]["floors"][0]["parts"];
    bool found = false;
    for (const Json& part : parts) {
        if (part["plynth_kind"] == "awning") {
            found = true;
            CHECK(part["plynth_id"] == id);
            CHECK_FALSE(part["faces"].empty());
        }
    }
    CHECK(found);
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("a plan with no awning builds no awning part", "[core][awning][parts]")
{
    Project p = test::squareProjectWithWalls();
    const BuildPlan plan = makeBuildPlan(p, {});
    for (const BuildPart& part : plan.floorParts.at(0)) CHECK(part.kind != "awning");
}

TEST_CASE("an awning on a curved wall has its runs meet on the bisector with no gap or overlap", "[core][awning][parts][roof246]")
{
    for (const char* style : {"dome", "box", "sloped"}) {
        for (const WallSide side : {WallSide::Left, WallSide::Right}) {
            INFO(style);
            Awning a = awningOnW1();
            a.style = style;
            a.side = side;
            Id id;
            Project p = test::squareProjectWithWalls();
            p.plan.floors[0].walls[0].bulge = 0.8;
            AddAwningCommand add("f1", a);
            test::requireOk(add.apply(p));
            id = add.newAwningId();
            const BuildPlan plan = makeBuildPlan(p, {});
            const BuildPart* part = partFor(plan, id);
            REQUIRE(part);
            double volume = 0.0;
            CHECK(closed(*part, volume));
            // Every joint between two runs is one set of corners, so the end cap of a run is the start cap of the next.
            std::map<std::vector<Key>, int> caps;
            for (const PartFace& face : part->faces) {
                std::vector<Key> keys;
                for (const Vec3& v : face.outline) keys.push_back(keyOf(v));
                std::sort(keys.begin(), keys.end());
                ++caps[keys];
            }
            std::size_t shared = 0;
            for (const auto& [keys, count] : caps) {
                if (count >= 2) ++shared;
            }
            CHECK(shared >= 2);
        }
    }
}

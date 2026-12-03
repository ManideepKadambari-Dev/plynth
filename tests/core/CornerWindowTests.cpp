#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/Choices.h>
#include <plynth/core/Facade.h>
#include <plynth/core/OpeningAssets.h>
#include <plynth/core/Trim.h>
#include <plynth/core/commands/OpeningCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// A corner window at p2 of the square: 1.2 m along each wall, sill 0.9, 1.2 high.
CornerWindow cornerAtP2()
{
    CornerWindow w;
    w.point = "p2";
    return w;
}

// The square project with a corner window added at p2, and the command that added it.
Project projectWithCorner(AddCornerWindowCommand& add)
{
    Project p = test::squareProjectWithWalls();
    test::requireOk(add.apply(p));
    return p;
}

// Says whether a problem with this code is reported for an object.
bool hasProblem(const std::vector<BuildProblem>& problems, const std::string& code, const std::string& object)
{
    return std::any_of(problems.begin(), problems.end(), [&](const BuildProblem& p) { return p.code == code && p.object == object; });
}

}

TEST_CASE("a corner window turns a corner of exactly two straight walls", "[core][corner]")
{
    Floor f = test::squareFloorWithWalls();
    const auto walls = cornerWindowWalls(f, "p2");
    REQUIRE(walls);
    CHECK(walls->first == "w1");
    CHECK(walls->second == "w2");
    CHECK_FALSE(cornerWindowWalls(f, "p9"));
    f.points.push_back({"p5", 6.0, -2.0, 0.0});
    Wall extra;
    extra.id = "w5";
    extra.from = "p2";
    extra.to = "p5";
    f.walls.push_back(extra);
    CHECK_FALSE(cornerWindowWalls(f, "p2"));
}

TEST_CASE("adding a corner window puts two joined windows at the corner and undoes", "[core][corner][commands]")
{
    Project p = test::squareProjectWithWalls();
    const Project before = p;
    AddCornerWindowCommand add(cornerAtP2());
    test::requireOk(add.apply(p));
    test::requirePlanValid(p.plan);
    const Floor& f = p.plan.floors[0];
    const Opening* a = findOpening(f, add.firstId());
    const Opening* b = findOpening(f, add.secondId());
    REQUIRE(a);
    REQUIRE(b);
    CHECK(a->wall == "w1");
    CHECK(b->wall == "w2");
    CHECK(a->corner);
    CHECK(b->corner);
    CHECK_FALSE(a->autoFrame);
    CHECK(a->type == OpeningType::Window);
    CHECK(a->offset == Approx(3.9 - 0.6));
    CHECK(b->offset == Approx(0.1 + 0.6));

    const std::optional<OpeningCorner> end = openingCorner(f, *a, HingeEnd::End);
    REQUIRE(end);
    CHECK(end->opening == b->id);
    CHECK(end->point == "p2");
    CHECK_FALSE(end->post);
    const std::optional<OpeningCorner> start = openingCorner(f, *b, HingeEnd::Start);
    REQUIRE(start);
    CHECK(start->opening == a->id);
    CHECK(facadeProblems(f).empty());

    const Id first = add.firstId();
    add.undo(p);
    CHECK(p == before);
    test::requireOk(add.apply(p));
    CHECK(add.firstId() == first);
}

TEST_CASE("adding a corner window refuses what cannot join", "[core][corner][commands]")
{
    const auto code = [](const CornerWindow& w) {
        Project p = test::squareProjectWithWalls();
        const Project before = p;
        AddCornerWindowCommand add(w);
        const Status s = add.apply(p);
        CHECK(p == before);
        return s.code;
    };
    CornerWindow w = cornerAtP2();
    w.point = "p9";
    CHECK(code(w) == ErrorCode::NotFound);
    w = cornerAtP2();
    w.post = 2.0;
    CHECK(code(w) == ErrorCode::InvalidValue);
    w = cornerAtP2();
    w.fill = "sliding_door";
    CHECK(code(w) == ErrorCode::InvalidValue);
    w = cornerAtP2();
    w.firstWidth = 5.0;
    CHECK(code(w) == ErrorCode::InvalidValue);
    w = cornerAtP2();
    w.height = 3.0;
    CHECK(code(w) == ErrorCode::InvalidValue);
}

TEST_CASE("a corner post goes to both windows and into the build job", "[core][corner][schema]")
{
    CornerWindow w = cornerAtP2();
    w.post = 0.12;
    w.fill = "fixed_window";
    AddCornerWindowCommand add(w);
    const Project p = projectWithCorner(add);
    const Floor& f = p.plan.floors[0];
    const std::optional<OpeningCorner> end = openingCorner(f, *findOpening(f, add.firstId()), HingeEnd::End);
    REQUIRE(end);
    REQUIRE(end->post);
    CHECK(*end->post == Approx(0.12));
    CHECK(cornerPostOwner(f, *findOpening(f, add.firstId()), HingeEnd::End)->id == std::min(add.firstId(), add.secondId()));

    const BuildPlan plan = makeBuildPlan(p, {});
    test::TempDir tmp("corner-job");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    bool found = false;
    for (const Json& o : job["params"]["floors"][0]["openings"]) {
        if (o["id"] != add.firstId()) continue;
        found = true;
        CHECK(o["fill"] == "fixed_window");
        CHECK(o["corner"]["start"].is_null());
        CHECK(o["corner"]["end"]["post"] == 0.12);
        CHECK_FALSE(o.contains("asset"));
    }
    CHECK(found);
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("a corner window gets no automatic catalog window", "[core][corner]")
{
    AddCornerWindowCommand add(cornerAtP2());
    const Project p = projectWithCorner(add);
    Opening o = *findOpening(p.plan.floors[0], add.firstId());
    AssetChoice choice;
    choice.id = "window_a";
    choice.categories = {std::string(kWindowCategory)};
    choice.size = ItemSize{o.width, 0.1, o.height};
    CHECK_FALSE(chooseOpeningAsset(o, true, {choice}, 0));
    o.corner = false;
    CHECK(chooseOpeningAsset(o, true, {choice}, 0) == std::optional<std::string>("window_a"));
}

TEST_CASE("a corner window with a catalog window or no partner is a plain window and says so", "[core][corner]")
{
    AddCornerWindowCommand add(cornerAtP2());
    Project p = projectWithCorner(add);
    Floor& f = p.plan.floors[0];
    findOpening(f, add.firstId())->frame = "big_window";
    CHECK_FALSE(openingCorner(f, *findOpening(f, add.secondId()), HingeEnd::Start));
    std::vector<BuildProblem> found = facadeProblems(f);
    CHECK(hasProblem(found, "corner_window_asset", add.firstId()));
    CHECK(hasProblem(found, "corner_window_alone", add.secondId()));

    std::erase_if(f.openings, [&](const Opening& o) { return o.id == add.firstId(); });
    found = facadeProblems(f);
    CHECK(hasProblem(found, "corner_window_alone", add.secondId()));
}

TEST_CASE("the windows of a corner window share one mitred sill on each face", "[core][corner][trim]")
{
    AddCornerWindowCommand add(cornerAtP2());
    const Project p = projectWithCorner(add);
    const BuildPlan plan = makeBuildPlan(p, {});
    const std::vector<TrimBuild> trim = trimBuild(p.plan.floors[0], plan.floors[0], p.settings.trim, {}, {});
    const auto sill = std::find_if(trim.begin(), trim.end(), [](const TrimBuild& t) { return t.kind == TrimKind::Sill; });
    REQUIRE(sill != trim.end());
    REQUIRE(sill->sweeps.size() == 2);
    for (const Sweep& s : sill->sweeps) {
        CHECK_FALSE(s.closed);
        CHECK(s.sections.size() == 3);
    }
    // The outer sill turns at the outer corner of the walls, (4.1, 0.1) in the world.
    bool outer = false;
    for (const Sweep& s : sill->sweeps) {
        double x = 0.0;
        double y = 0.0;
        for (const Vec3& q : s.sections[1]) {
            x += q.x;
            y += q.y;
        }
        x /= static_cast<double>(s.sections[1].size());
        y /= static_cast<double>(s.sections[1].size());
        if (x > 4.1 - 0.01 && y > 0.1 - 0.01) outer = true;
    }
    CHECK(outer);
}

TEST_CASE("setting a corner post changes both windows of the pair and undoes", "[core][corner][commands]")
{
    AddCornerWindowCommand add(cornerAtP2());
    Project p = projectWithCorner(add);
    const Project before = p;
    SetOpeningCornerCommand set(add.secondId(), true, 0.1);
    test::requireOk(set.apply(p));
    const Floor& f = p.plan.floors[0];
    CHECK(findOpening(f, add.firstId())->cornerPost == std::optional<double>(0.1));
    CHECK(findOpening(f, add.secondId())->cornerPost == std::optional<double>(0.1));
    set.undo(p);
    CHECK(p == before);

    SetOpeningCornerCommand off(add.firstId(), false, std::nullopt);
    test::requireOk(off.apply(p));
    CHECK_FALSE(findOpening(p.plan.floors[0], add.firstId())->corner);
    CHECK(hasProblem(facadeProblems(p.plan.floors[0]), "corner_window_alone", add.secondId()));

    Project doors = test::squareProjectWithWalls();
    Opening door = test::doorOn("w1", 2.0);
    door.id = "o1";
    doors.plan.floors[0].openings.push_back(door);
    SetOpeningCornerCommand onDoor("o1", true, std::nullopt);
    CHECK(onDoor.apply(doors).code == ErrorCode::InvalidValue);
    SetOpeningCornerCommand badPost("o1", false, 3.0);
    CHECK(badPost.apply(doors).code == ErrorCode::InvalidValue);
    SetOpeningCornerCommand missing("o9", true, std::nullopt);
    CHECK(missing.apply(doors).code == ErrorCode::NotFound);
}

TEST_CASE("plans without corner windows build their corner glass and sills as before", "[core][corner]")
{
    Project p = test::squareProjectWithWalls();
    Opening a;
    a.id = "o1";
    a.wall = "w1";
    a.type = OpeningType::Window;
    a.offset = 2.0;
    a.width = 1.2;
    a.sill = 0.9;
    a.height = 1.2;
    p.plan.floors[0].openings.push_back(a);
    const BuildPlan plan = makeBuildPlan(p, {});
    const std::vector<TrimBuild> trim = trimBuild(p.plan.floors[0], plan.floors[0], p.settings.trim, {}, {});
    const auto sill = std::find_if(trim.begin(), trim.end(), [](const TrimBuild& t) { return t.kind == TrimKind::Sill; });
    REQUIRE(sill != trim.end());
    CHECK(sill->sweeps.size() == 2);
    CHECK(facadeProblems(p.plan.floors[0]).empty());
}

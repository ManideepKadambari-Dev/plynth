#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BayWindows.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/Roofs.h>
#include <plynth/core/commands/BayWindowCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// A bay on the outer (left) face of wall w1 of the square, centred on it.
BayWindow bayOnW1()
{
    BayWindow b = defaultBayWindow("w1", 2.0);
    b.side = WallSide::Left;
    return b;
}

// The square project with one bay added by a command, and that bay's id.
Project projectWithBay(const BayWindow& bay, Id& id)
{
    Project p = test::squareProjectWithWalls();
    AddBayWindowCommand add("f1", bay);
    test::requireOk(add.apply(p));
    id = add.newBayWindowId();
    return p;
}

// The square project with a second floor f2 holding the same square, walls w5 to w8 over w1 to w4.
Project twoFloorSquare()
{
    Project p = test::squareProjectWithWalls();
    Floor upper = test::squareFloorWithWalls();
    upper.id = "f2";
    upper.name = "Floor 2";
    for (std::size_t i = 0; i < upper.points.size(); ++i) upper.points[i].id = "p" + std::to_string(i + 5);
    for (std::size_t i = 0; i < upper.walls.size(); ++i) {
        Wall& w = upper.walls[i];
        w.id = "w" + std::to_string(i + 5);
        w.from = "p" + std::to_string(i + 5);
        w.to = "p" + std::to_string((i + 1) % 4 + 5);
    }
    p.plan.floors.push_back(upper);
    return p;
}

// The part a floor got for an id. Null when there is none.
const BuildPart* partFor(const BuildPlan& plan, const Id& id, std::size_t floor = 0)
{
    for (const BuildPart& part : plan.floorParts.at(floor)) {
        if (part.id == id) return &part;
    }
    return nullptr;
}

// The smallest and largest of one coordinate over every face and prism point of a part.
std::pair<double, double> range(const BuildPart& part, double Vec3::*axis)
{
    double low = 1e300;
    double high = -1e300;
    const auto take = [&](double v) {
        low = std::min(low, v);
        high = std::max(high, v);
    };
    for (const PartFace& face : part.faces) {
        for (const Vec3& p : face.outline) take(p.*axis);
    }
    for (const PartPrism& prism : part.prisms) {
        for (const Vec2& p : prism.outline) {
            if (axis == &Vec3::x) take(p.x);
            if (axis == &Vec3::y) take(p.y);
        }
        if (axis == &Vec3::z) {
            take(prism.bottom);
            take(prism.top);
        }
    }
    return {low, high};
}

// Says whether a problem with this code is reported for an object.
bool hasProblem(const std::vector<BuildProblem>& problems, const std::string& code, const std::string& object)
{
    return std::any_of(problems.begin(), problems.end(), [&](const BuildProblem& p) { return p.code == code && p.object == object; });
}

}

TEST_CASE("the built-in bay shapes are registered in order", "[core][bay]")
{
    const std::vector<const BayShape*> shapes = allBayShapes();
    REQUIRE(shapes.size() >= 3);
    CHECK(shapes[0]->id() == "canted");
    CHECK(shapes[1]->id() == "box");
    CHECK(shapes[2]->id() == "bow");
    CHECK(findBayShape("canted")->usesAngle());
    CHECK_FALSE(findBayShape("box")->usesAngle());
    CHECK(findBayShape("spinning") == nullptr);
}

TEST_CASE("bay outlines start and end on the wall face and reach the projection", "[core][bay]")
{
    for (const char* shape : {"canted", "box", "bow"}) {
        INFO(shape);
        BayWindow b = bayOnW1();
        b.shape = shape;
        const std::vector<Vec2> outline = bayWindowOutline(b);
        REQUIRE(outline.size() >= 4);
        CHECK(outline.front().x == Approx(-b.width / 2.0));
        CHECK(outline.front().y == Approx(0.0).margin(1e-9));
        CHECK(outline.back().x == Approx(b.width / 2.0));
        CHECK(outline.back().y == Approx(0.0).margin(1e-9));
        double farthest = 0.0;
        for (const Vec2& p : outline) farthest = std::max(farthest, p.y);
        CHECK(farthest <= b.projection + 1e-9);
        CHECK(farthest >= b.projection * 0.9);
    }
    BayWindow canted = bayOnW1();
    canted.angle = 45.0;
    const std::vector<Vec2> c = bayWindowOutline(canted);
    CHECK(c[1].x == Approx(-1.2 + 0.8));
    CHECK(c[1].y == Approx(0.8));
    BayWindow unknown = bayOnW1();
    unknown.shape = "spinning";
    CHECK(bayWindowOutline(unknown) == c);
}

TEST_CASE("bay window values are checked", "[core][bay]")
{
    CHECK(checkBayWindowValues(bayOnW1(), "").ok());
    const auto refused = [](auto change, const std::string& where) {
        BayWindow b = bayOnW1();
        change(b);
        const Status s = checkBayWindowValues(b, "/floors/0/bay_windows/0");
        CHECK(s.code == ErrorCode::InvalidValue);
        CHECK(s.where == "/floors/0/bay_windows/0/" + where);
    };
    refused([](BayWindow& b) { b.width = 0.3; }, "width");
    refused([](BayWindow& b) { b.projection = 4.0; }, "projection");
    refused([](BayWindow& b) { b.angle = 90.0; }, "angle");
    refused([](BayWindow& b) { b.sill = -0.1; }, "sill");
    refused([](BayWindow& b) { b.height = std::nan(""); }, "height");
    refused([](BayWindow& b) { b.shape = "Bad Shape"; }, "shape");
    refused([](BayWindow& b) { b.roofPitch = 80.0; }, "roof_pitch");
    refused([](BayWindow& b) { b.material = "no good"; }, "material");
}

TEST_CASE("adding a bay window gives it an id and undoes", "[core][bay][commands]")
{
    Project p = test::squareProjectWithWalls();
    const Project before = p;
    AddBayWindowCommand add("f1", bayOnW1());
    test::requireOk(add.apply(p));
    const Id id = add.newBayWindowId();
    CHECK(id.rfind(std::string(kBayWindowIdPrefix), 0) == 0);
    REQUIRE(p.plan.floors[0].bayWindows.size() == 1);
    test::requirePlanValid(p.plan);
    add.undo(p);
    CHECK(p == before);
    test::requireOk(add.apply(p));
    CHECK(p.plan.floors[0].bayWindows[0].id == id);

    BayWindow changed = p.plan.floors[0].bayWindows[0];
    changed.shape = "box";
    changed.width = 1.6;
    SetBayWindowCommand set(id, changed);
    const Project added = p;
    test::requireOk(set.apply(p));
    CHECK(p.plan.floors[0].bayWindows[0].shape == "box");
    set.undo(p);
    CHECK(p == added);
}

TEST_CASE("adding a bay window refuses what does not fit", "[core][bay][commands]")
{
    const auto code = [](const BayWindow& b, const Id& floor = "f1") {
        Project p = test::squareProjectWithWalls();
        AddBayWindowCommand add(floor, b);
        const Project before = p;
        const Status s = add.apply(p);
        CHECK(p == before);
        return s.code;
    };
    CHECK(code(bayOnW1(), "f9") == ErrorCode::NotFound);
    BayWindow b = bayOnW1();
    b.wall = "w9";
    CHECK(code(b) == ErrorCode::NotFound);
    b = bayOnW1();
    b.shape = "spinning";
    CHECK(code(b) == ErrorCode::InvalidValue);
    b = bayOnW1();
    b.roofType = "no_such_roof";
    CHECK(code(b) == ErrorCode::InvalidValue);
    b = bayOnW1();
    b.width = 4.0;
    CHECK(code(b) == ErrorCode::InvalidValue);
    b = bayOnW1();
    b.height = 2.6; // sill 0.5 and this reach past the 3 metre wall
    CHECK(code(b) == ErrorCode::InvalidValue);
    b = bayOnW1();
    b.angle = 20.0; // the canted sides would cross before the front
    CHECK(code(b) == ErrorCode::InvalidValue);
    b = bayOnW1();
    b.toFloor = "f9";
    CHECK(code(b) == ErrorCode::NotFound);

    Project p = test::squareProjectWithWalls();
    Opening door = test::doorOn("w1", 2.0);
    door.id = "o1";
    p.plan.floors[0].openings.push_back(door);
    AddBayWindowCommand onDoor("f1", bayOnW1());
    CHECK(onDoor.apply(p).code == ErrorCode::InvalidValue);

    Id id;
    Project withOne = projectWithBay(bayOnW1(), id);
    BayWindow second = bayOnW1();
    second.offset = 2.5;
    AddBayWindowCommand overlap("f1", second);
    CHECK(overlap.apply(withOne).code == ErrorCode::InvalidValue);
}

TEST_CASE("withBayWindows cuts a plain opening for each bay and leaves other plans alone", "[core][bay]")
{
    const Project plain = test::squareProjectWithWalls();
    CHECK(withBayWindows(plain) == plain);

    BayWindow b = bayOnW1();
    b.base = 0.4;
    Id id;
    const Project p = projectWithBay(b, id);
    const Project built = withBayWindows(p);
    const Opening* o = findOpening(built.plan.floors[0], id + "_o");
    REQUIRE(o);
    CHECK(o->wall == "w1");
    CHECK(o->type == OpeningType::Plain);
    CHECK_FALSE(o->autoFrame);
    CHECK(o->offset == Approx(2.0));
    CHECK(o->width == Approx(2.4 - 2.0 * kBayPostWidth));
    CHECK(o->sill == Approx(0.4));
    CHECK(o->height == Approx(b.sill + b.height));
    CHECK(p.plan.floors[0].openings.empty());
}

TEST_CASE("every bay shape and roof builds a part in front of the wall", "[core][bay][parts]")
{
    for (const char* shape : {"canted", "box", "bow"}) {
        for (const char* roof : {"hip", "gable", "flat"}) {
            INFO(shape << " " << roof);
            BayWindow b = bayOnW1();
            b.shape = shape;
            b.roofType = roof;
            Id id;
            const Project p = projectWithBay(b, id);
            const BuildPlan plan = makeBuildPlan(p, {});
            const BuildPart* part = partFor(plan, id);
            REQUIRE(part);
            CHECK(part->object == "f1_" + id + "_Bay");
            CHECK(part->kind == "bay_window");
            CHECK_FALSE(part->prisms.empty());
            CHECK(part->collision.size() == 1);
            const auto [y0, y1] = range(*part, &Vec3::y);
            CHECK(y0 >= 0.1 - kBayPostWidth / 2.0 - 1e-6);
            CHECK(y1 <= 0.1 + b.projection + kBayWallThickness / 2.0 + kBayRoofOverhang + 1e-6);
            CHECK(y1 >= 0.1 + b.projection);
            const auto [x0, x1] = range(*part, &Vec3::x);
            // The eaves of a canted bay are mitred at the wall, so they reach out by the overhang over the sine of the angle.
            const double grow = kBayWallThickness / 2.0 + kBayRoofOverhang;
            const double reach = std::string(shape) == "canted" ? grow / std::sin(b.angle * 3.14159265358979323846 / 180.0)
                                                                : kBayWallThickness + kBayRoofOverhang;
            CHECK(x0 >= 2.0 - b.width / 2.0 - reach - 1e-6);
            CHECK(x1 <= 2.0 + b.width / 2.0 + reach + 1e-6);
            const auto [z0, z1] = range(*part, &Vec3::z);
            CHECK(z0 == Approx(-kBaySlabThickness));
            CHECK(z1 >= b.sill + b.height + kBayHeaderHeight - 1e-6);
            CHECK(std::none_of(plan.problems.begin(), plan.problems.end(), [&](const BuildProblem& q) { return q.object == id; }));
            const auto cut = std::find_if(plan.floors[0].openings.begin(), plan.floors[0].openings.end(),
                                          [&](const OpeningBuild& o) { return o.id == id + "_o"; });
            CHECK(cut != plan.floors[0].openings.end());
        }
    }
}

TEST_CASE("an oriel stands on its base and the roof faces use the roof and soffit slots", "[core][bay][parts]")
{
    BayWindow b = bayOnW1();
    b.base = 0.4;
    b.sill = 0.3;
    b.height = 1.5;
    b.roofMaterial = "roof_tiles";
    Id id;
    const Project p = projectWithBay(b, id);
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partFor(plan, id);
    REQUIRE(part);
    const auto [z0, z1] = range(*part, &Vec3::z);
    CHECK(z0 == Approx(0.4 - kBaySlabThickness));
    CHECK(z1 > 0.4 + 0.3 + 1.5 + kBayHeaderHeight);
    const bool soffit = std::any_of(part->faces.begin(), part->faces.end(),
                                    [](const PartFace& f) { return f.slot.find("Soffit") != std::string::npos; });
    CHECK(soffit);
}

TEST_CASE("a bay through two floors cuts both walls and builds one part", "[core][bay][parts]")
{
    Project p = twoFloorSquare();
    BayWindow b = bayOnW1();
    b.toFloor = "f2";
    AddBayWindowCommand add("f1", b);
    test::requireOk(add.apply(p));
    const Id id = add.newBayWindowId();

    const BayStoreys storeys = bayWindowStoreys(p.plan, 0, p.plan.floors[0].bayWindows[0]);
    REQUIRE(storeys.storeys.size() == 2);
    CHECK_FALSE(storeys.cut);
    CHECK(storeys.storeys[1].wall == "w5");
    CHECK(storeys.storeys[1].side == WallSide::Left);

    const Project built = withBayWindows(p);
    CHECK(findOpening(built.plan.floors[0], id + "_o"));
    const Opening* upper = findOpening(built.plan.floors[1], id + "_o2");
    REQUIRE(upper);
    CHECK(upper->sill == Approx(0.0));

    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partFor(plan, id);
    REQUIRE(part);
    CHECK(partFor(plan, id, 1) == nullptr);
    const std::vector<double> levels = floorElevations(p.plan);
    const auto [z0, z1] = range(*part, &Vec3::z);
    CHECK(z1 >= levels[1] + b.sill + b.height + kBayHeaderHeight - 1e-6);
    CHECK_FALSE(hasProblem(plan.problems, "bay_window_cut", id));
}

TEST_CASE("a bay stops where no wall stands in line above and says so", "[core][bay][parts]")
{
    Project p = twoFloorSquare();
    std::erase_if(p.plan.floors[1].walls, [](const Wall& w) { return w.id == "w5"; });
    BayWindow b = bayOnW1();
    b.toFloor = "f2";
    AddBayWindowCommand add("f1", b);
    test::requireOk(add.apply(p));
    const Id id = add.newBayWindowId();
    const BuildPlan plan = makeBuildPlan(p, {});
    CHECK(partFor(plan, id));
    CHECK(hasProblem(plan.problems, "bay_window_cut", id));
}

TEST_CASE("a bay whose wall is gone or whose shape is unknown is reported", "[core][bay][parts]")
{
    Id id;
    Project p = projectWithBay(bayOnW1(), id);
    p.plan.floors[0].bayWindows[0].shape = "spinning";
    BuildPlan plan = makeBuildPlan(p, {});
    CHECK(hasProblem(plan.problems, "bay_window_shape_unknown", id));
    CHECK(partFor(plan, id));

    p.plan.floors[0].bayWindows[0].wall = "w9";
    plan = makeBuildPlan(p, {});
    CHECK(hasProblem(plan.problems, "bay_window_wall_missing", id));
    CHECK(partFor(plan, id) == nullptr);
}

TEST_CASE("a bay goes into the build job and fits the job schema", "[core][bay][schema]")
{
    Id id;
    const Project p = projectWithBay(bayOnW1(), id);
    const BuildPlan plan = makeBuildPlan(p, {});
    test::TempDir tmp("bay-job");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    bool found = false;
    for (const Json& part : job["params"]["floors"][0]["parts"]) {
        if (part["plynth_kind"] == "bay_window") {
            found = true;
            CHECK(part["plynth_id"] == id);
        }
    }
    CHECK(found);
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("a plan with no bay window builds no bay part", "[core][bay][parts]")
{
    const Project p = test::squareProjectWithWalls();
    const BuildPlan plan = makeBuildPlan(p, {});
    for (const BuildPart& part : plan.floorParts.at(0)) CHECK(part.kind != "bay_window");
}

TEST_CASE("a bay window's roof that would reach into the main roof's eaves is built flat with a warning", "[core][bay][parts][roof246]")
{
    BayWindow b = bayOnW1();
    b.roofType = "hip";
    b.roofPitch = 60.0;
    Id id;
    Project p = projectWithBay(b, id);

    // Under the default flat roof with a parapet nothing hangs out over the bay, so its roof keeps its pitch.
    const BuildPlan free = makeBuildPlan(p, {});
    const BuildPart* open = partFor(free, id);
    REQUIRE(open);
    const double pitchedTop = range(*open, &Vec3::z).second;
    CHECK(pitchedTop > b.sill + b.height + kBayHeaderHeight + 0.5);
    CHECK(std::none_of(free.problems.begin(), free.problems.end(), [&](const BuildProblem& q) { return q.object == id; }));

    // Under a gable roof with a wide overhang the steep hip would run up into the eaves.
    p.plan.roof.type = "gable";
    p.plan.roof.pitch = 20.0;
    p.plan.roof.overhang = 0.8;
    const BuildPlan under = makeBuildPlan(p, {});
    const BuildPart* flat = partFor(under, id);
    REQUIRE(flat);
    const double top = b.sill + b.height + kBayHeaderHeight;
    CHECK(range(*flat, &Vec3::z).second == Approx(top + kRoofThickness).margin(1e-6));
    const auto warned = std::find_if(under.problems.begin(), under.problems.end(), [&](const BuildProblem& q) {
        return q.object == id && q.code == "bay_window_roof_flattened";
    });
    REQUIRE(warned != under.problems.end());
    CHECK(warned->severity == BuildSeverity::Warning);
}

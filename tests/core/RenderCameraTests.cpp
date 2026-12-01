#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/Build.h>
#include <plynth/core/BuildGeometry.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/Render.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using Catch::Approx;
namespace fs = std::filesystem;

constexpr double kPi = 3.14159265358979323846;

namespace {

// Writes the start of a PNG file: enough for the size check.
void writePngHead(const fs::path& file, int width, int height)
{
    std::ofstream out(file, std::ios::binary);
    const unsigned char signature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    out.write(reinterpret_cast<const char*>(signature), 8);
    const auto big = [&](unsigned value) {
        const char bytes[4] = {static_cast<char>(value >> 24), static_cast<char>(value >> 16),
                               static_cast<char>(value >> 8), static_cast<char>(value)};
        out.write(bytes, 4);
    };
    big(13);
    out.write("IHDR", 4);
    big(static_cast<unsigned>(width));
    big(static_cast<unsigned>(height));
    const char rest[9] = {8, 6, 0, 0, 0, 0, 0, 0, 0};
    out.write(rest, 9);
}

// Gives a copy of a floor ids of its own, since point and wall ids are unique across the whole plan.
void renumber(Floor& floor, int offset)
{
    const auto shifted = [&](const std::string& id) { return id.substr(0, 1) + std::to_string(std::stoi(id.substr(1)) + offset); };
    for (Point& point : floor.points) point.id = shifted(point.id);
    for (Wall& wall : floor.walls) {
        wall.id = shifted(wall.id);
        wall.from = shifted(wall.from);
        wall.to = shifted(wall.to);
    }
}

// A room made of the given walls.
Room roomOf(const std::string& id, std::vector<Id> walls)
{
    Room room;
    room.id = id;
    room.walls = std::move(walls);
    return room;
}

// A saved project with a stand in build folder: the project is its own built plan.
struct CameraFixture {
    CameraFixture(const std::string& tag, Project p) : tmp(tag), project(std::move(p))
    {
        folder = tmp.path() / fs::path(u8"Kamera ä");
        requireOk(saveProject(project, folder, {}));
        fs::create_directories(folder / "build");
        Json json = Json::object();
        json["plan_fingerprint"] = planFingerprint(project);
        json["plan"] = planToJson(project.plan);
        std::ofstream(folder / "build" / "built-plan.json", std::ios::binary) << json.dump(2);
        std::ofstream(folder / "build" / "building.fbx", std::ios::binary) << "FBX";
    }

    RenderPlan prepare(const RenderOptions& options) const { return prepareRender(folder, project, options); }

    TempDir tmp;
    fs::path folder;
    Project project;
};

// Two square floors. f1 holds room r1, door o1 on w1 at offset 2, sofa item i1 at (2, 2) and generator item i2
// at (3, 3); f2 holds room r2 and item i3.
Project twoFloorProject()
{
    Project project = squareProjectWithWalls();
    Floor& lower = project.plan.floors[0];
    lower.rooms.push_back(roomOf("r1", {"w1", "w2", "w3", "w4"}));
    Opening door = doorOn("w1", 2.0);
    door.id = "o1";
    lower.openings.push_back(door);
    Item sofa;
    sofa.id = "i1";
    sofa.asset = "sofa";
    sofa.room = "r1";
    sofa.x = 2.0;
    sofa.y = 2.0;
    sofa.size = {2.0, 1.0, 0.8};
    lower.items.push_back(sofa);
    Item bench;
    bench.id = "i2";
    bench.room = "r1";
    bench.x = 3.0;
    bench.y = 3.0;
    bench.size = {1.0, 0.5, 0.5};
    bench.generator = GeneratorUse{"bench", {}};
    lower.items.push_back(bench);

    Floor upper = squareFloorWithWalls();
    upper.id = "f2";
    upper.name = "Floor 2";
    renumber(upper, 4);
    upper.rooms.push_back(roomOf("r2", {"w5", "w6", "w7", "w8"}));
    Item chair;
    chair.id = "i3";
    chair.asset = "chair";
    chair.room = "r2";
    chair.x = 1.0;
    chair.y = 1.0;
    chair.size = {0.5, 0.5, 1.0};
    upper.items.push_back(chair);
    project.plan.floors.push_back(upper);
    return project;
}

// A floor with one L shaped room: a horizontal arm 7 by 3 and a vertical arm 2 by 3 below its left end.
Project lShapedProject()
{
    Project project = makeNewProject();
    Floor f;
    f.id = "f1";
    f.name = "Floor 1";
    f.points = {{"p1", 0.0, 0.0, 0.0}, {"p2", 7.0, 0.0, 0.0}, {"p3", 7.0, 3.0, 0.0},
                {"p4", 2.0, 3.0, 0.0}, {"p5", 2.0, 6.0, 0.0}, {"p6", 0.0, 6.0, 0.0}};
    for (int i = 0; i < 6; ++i) {
        Wall w;
        w.id = "w" + std::to_string(i + 1);
        w.from = "p" + std::to_string(i + 1);
        w.to = "p" + std::to_string((i + 1) % 6 + 1);
        w.thickness = 0.2;
        f.walls.push_back(w);
    }
    f.rooms.push_back(roomOf("r1", {"w1", "w2", "w3", "w4", "w5", "w6"}));
    project.plan.floors[0] = f;
    return project;
}

Vec3 sub(Vec3 a, Vec3 b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

double length(Vec3 v)
{
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

void requireNear(Vec3 actual, Vec3 expected, double margin = 1e-6)
{
    INFO("actual " << actual.x << ", " << actual.y << ", " << actual.z);
    INFO("expected " << expected.x << ", " << expected.y << ", " << expected.z);
    REQUIRE(actual.x == Approx(expected.x).margin(margin));
    REQUIRE(actual.y == Approx(expected.y).margin(margin));
    REQUIRE(actual.z == Approx(expected.z).margin(margin));
}

}

TEST_CASE("without a camera option the plan has no camera and shows everything", "[render][camera]") {
    CameraFixture f("camera-none", twoFloorProject());
    const RenderPlan plan = f.prepare({});
    requireOk(plan.status);
    REQUIRE_FALSE(plan.camera.has_value());
    REQUIRE(plan.showOnly.empty());
}

TEST_CASE("a target camera orbits the point at the yaw, pitch and distance", "[render][camera]") {
    CameraFixture f("camera-target", twoFloorProject());
    const std::vector<double> levels = floorElevations(f.project.plan);

    RenderOptions o;
    o.target = RenderTarget{"f1", 2.0, 2.0, 1.0};
    o.distance = 10.0;
    o.yaw = 90.0;
    o.pitch = 30.0;
    o.fieldOfView = 60.0;
    const RenderPlan plan = f.prepare(o);
    requireOk(plan.status);
    REQUIRE(plan.camera.has_value());
    requireNear(plan.camera->target, {2.0, -2.0, 1.0});
    requireNear(plan.camera->position, {2.0 + 10.0 * std::cos(30.0 * kPi / 180.0), -2.0, 1.0 + 5.0});
    REQUIRE(plan.camera->fieldOfView == 60.0);

    SECTION("yaw 0 looks from the front of the plan, which is world minus Y") {
        o.yaw = 0.0;
        o.pitch = 45.0;
        const RenderPlan front = f.prepare(o);
        requireOk(front.status);
        REQUIRE(front.camera->position.y < front.camera->target.y);
        REQUIRE(front.camera->position.x == Approx(2.0).margin(1e-6));
    }

    SECTION("the target's z is above the level of its floor, with defaults for the rest") {
        RenderOptions upper;
        upper.target = RenderTarget{"f2", 1.0, 1.0, 0.5};
        const RenderPlan plan2 = f.prepare(upper);
        requireOk(plan2.status);
        REQUIRE(plan2.camera->target.z == Approx(levels[1] + 0.5));
        REQUIRE(length(sub(plan2.camera->position, plan2.camera->target)) == Approx(6.0));
        REQUIRE(plan2.camera->fieldOfView == kDefaultFieldOfView);
    }
}

TEST_CASE("a frame camera fills about two thirds of the picture with the item", "[render][camera]") {
    CameraFixture f("camera-frame-item", twoFloorProject());
    RenderOptions o;
    o.frame = "i1";
    const RenderPlan plan = f.prepare(o);
    requireOk(plan.status);
    REQUIRE(plan.camera.has_value());

    // The sofa covers x 1 to 3, y 1.5 to 2.5 on the plan and 0 to 0.8 high.
    requireNear(plan.camera->target, {2.0, -2.0, 0.4});
    const double radius = std::sqrt(2.0 * 2.0 + 1.0 * 1.0 + 0.8 * 0.8) / 2.0;
    const double half = 45.0 * kPi / 180.0 / 2.0;
    REQUIRE(length(sub(plan.camera->position, plan.camera->target)) == Approx(radius / (std::sin(half) * 2.0 / 3.0)));
    REQUIRE(plan.camera->fieldOfView == kDefaultFieldOfView);
    REQUIRE(plan.options.yaw == 45.0);
    REQUIRE(plan.options.pitch == 25.0);
    REQUIRE(plan.showOnly.empty());

    SECTION("a distance wins over the fitted one") {
        o.distance = 3.0;
        const RenderPlan closer = f.prepare(o);
        requireOk(closer.status);
        REQUIRE(length(sub(closer.camera->position, closer.camera->target)) == Approx(3.0));
    }

    SECTION("a narrow picture is fitted by its width") {
        o.width = 200;
        o.height = 800;
        const RenderPlan tall = f.prepare(o);
        requireOk(tall.status);
        REQUIRE(length(sub(tall.camera->position, tall.camera->target)) > length(sub(plan.camera->position, plan.camera->target)));
    }

    SECTION("an item on the upper floor is framed above that floor's level") {
        o.frame = "i3";
        const RenderPlan upper = f.prepare(o);
        requireOk(upper.status);
        REQUIRE(upper.camera->target.z == Approx(floorElevations(f.project.plan)[1] + 0.5));
    }
}

TEST_CASE("a frame camera can look at an opening", "[render][camera]") {
    CameraFixture f("camera-frame-opening", twoFloorProject());
    RenderOptions o;
    o.frame = "o1";
    o.yaw = 0.0;
    const RenderPlan plan = f.prepare(o);
    requireOk(plan.status);
    // The door covers x 1.55 to 2.45 on the wall w1 (y 0, 0.2 thick) and 0 to 2.1 high.
    requireNear(plan.camera->target, {2.0, 0.0, 1.05});
    REQUIRE(plan.camera->position.y < plan.camera->target.y);
    const double radius = std::sqrt(0.9 * 0.9 + 0.2 * 0.2 + 2.1 * 2.1) / 2.0;
    const double half = 45.0 * kPi / 180.0 / 2.0;
    REQUIRE(length(sub(plan.camera->position, plan.camera->target)) == Approx(radius / (std::sin(half) * 2.0 / 3.0)));
}

TEST_CASE("an inside camera stands at eye height at the farthest point from the walls", "[render][camera]") {
    CameraFixture f("camera-inside", twoFloorProject());
    RenderOptions o;
    o.inside = RenderInside{"r1", std::nullopt, std::nullopt, kDefaultEyeHeight};
    const RenderPlan plan = f.prepare(o);
    requireOk(plan.status);
    REQUIRE(plan.camera.has_value());
    // The floor of the square room is 0.1 to 3.9 each way, so the middle is the one farthest point.
    requireNear(plan.camera->position, {2.0, -2.0, 1.6});
    // Yaw 0 and no tilt look toward the top of the plan, which is world plus Y.
    requireNear(plan.camera->target, {2.0, -1.0, 1.6});
    REQUIRE(plan.camera->fieldOfView == kDefaultInsideFieldOfView);
    REQUIRE(plan.options.yaw == 0.0);
    REQUIRE(plan.options.pitch == 0.0);

    SECTION("yaw turns clockwise on the plan and pitch tilts below level") {
        o.yaw = 90.0;
        o.pitch = 30.0;
        o.fieldOfView = 90.0;
        const RenderPlan turned = f.prepare(o);
        requireOk(turned.status);
        requireNear(turned.camera->target, {2.0 - std::cos(30.0 * kPi / 180.0), -2.0, 1.6 - 0.5});
        REQUIRE(turned.camera->fieldOfView == 90.0);
    }

    SECTION("a given point is used as it is") {
        o.inside = RenderInside{"r1", 1.0, 1.5, 1.2};
        const RenderPlan chosen = f.prepare(o);
        requireOk(chosen.status);
        requireNear(chosen.camera->position, {1.0, -1.5, 1.2});
    }

    SECTION("a room of the upper floor stands above that floor's level") {
        o.inside = RenderInside{"r2", std::nullopt, std::nullopt, 1.6};
        const RenderPlan upper = f.prepare(o);
        requireOk(upper.status);
        REQUIRE(upper.camera->position.z == Approx(floorElevations(f.project.plan)[1] + 1.6));
    }
}

TEST_CASE("the inside point of an L shaped room is in its wide arm, away from every wall", "[render][camera]") {
    CameraFixture f("camera-inside-l", lShapedProject());
    RenderOptions o;
    o.inside = RenderInside{"r1", std::nullopt, std::nullopt, kDefaultEyeHeight};
    const RenderPlan plan = f.prepare(o);
    requireOk(plan.status);
    const Vec3 at = plan.camera->position;
    // The wide arm is 3 m across with 0.2 m walls, so the best point is 1.5 m from both of its long walls. The
    // narrow arm is only 2 m across, so it never wins.
    REQUIRE(at.y == Approx(-1.5).margin(1e-6));
    REQUIRE(at.x >= 1.5 - 1e-6);
    REQUIRE(at.x <= 5.5 + 1e-6);
    REQUIRE(at.z == Approx(1.6));
}

TEST_CASE("an isolated item shows its object, its floor's walls, thresholds and room floors", "[render][camera]") {
    CameraFixture f("camera-isolate", twoFloorProject());
    RenderOptions o;
    o.isolate = "i1";
    const RenderPlan plan = f.prepare(o);
    requireOk(plan.status);
    const std::vector<std::string> expected = {"sofa_i1", "f1_Walls", "f1_Thresholds", "f1_r1_Floor"};
    REQUIRE(plan.showOnly == expected);

    // With no camera of its own, the isolated item is framed.
    RenderOptions framed;
    framed.frame = "i1";
    const RenderPlan same = f.prepare(framed);
    requireOk(same.status);
    REQUIRE(plan.camera == same.camera);

    SECTION("a generator item is named after its generator") {
        o.isolate = "i2";
        const RenderPlan generated = f.prepare(o);
        requireOk(generated.status);
        REQUIRE(generated.showOnly.front() == "bench_i2");
    }

    SECTION("an item of the upper floor takes that floor's objects") {
        o.isolate = "i3";
        const RenderPlan upper = f.prepare(o);
        requireOk(upper.status);
        const std::vector<std::string> names = {"chair_i3", "f2_Walls", "f2_Thresholds", "f2_r2_Floor"};
        REQUIRE(upper.showOnly == names);
    }

    SECTION("a camera of its own wins over framing the item") {
        o.target = RenderTarget{"f1", 0.0, 0.0, 0.0};
        o.distance = 8.0;
        const RenderPlan targeted = f.prepare(o);
        requireOk(targeted.status);
        requireNear(targeted.camera->target, {0.0, 0.0, 0.0});
        REQUIRE(targeted.showOnly == expected);

        RenderOptions other;
        other.isolate = "i1";
        other.frame = "o1";
        const RenderPlan door = f.prepare(other);
        requireOk(door.status);
        requireNear(door.camera->target, {2.0, 0.0, 1.05});
        REQUIRE(door.showOnly == expected);
    }
}

TEST_CASE("every camera refusal gives its error", "[render][camera]") {
    CameraFixture f("camera-refusals", twoFloorProject());
    const auto code = [&](const RenderOptions& options) { return f.prepare(options).status.code; };
    const double nan = std::numeric_limits<double>::quiet_NaN();

    SECTION("not found") {
        RenderOptions o;
        o.target = RenderTarget{"f9", 0.0, 0.0, 0.0};
        REQUIRE(code(o) == ErrorCode::NotFound);
        o = {};
        o.frame = "i9";
        REQUIRE(code(o) == ErrorCode::NotFound);
        o.frame = "r1"; // a room is neither an item nor an opening
        REQUIRE(code(o) == ErrorCode::NotFound);
        o = {};
        o.inside = RenderInside{"r9", std::nullopt, std::nullopt, kDefaultEyeHeight};
        REQUIRE(code(o) == ErrorCode::NotFound);
        o = {};
        o.isolate = "i9";
        REQUIRE(code(o) == ErrorCode::NotFound);
        o.isolate = "o1"; // an opening is not an item
        REQUIRE(code(o) == ErrorCode::NotFound);
    }

    SECTION("more than one camera") {
        RenderOptions o;
        o.target = RenderTarget{"f1", 0.0, 0.0, 0.0};
        o.frame = "i1";
        REQUIRE(code(o) == ErrorCode::InvalidValue);
        o = {};
        o.frame = "i1";
        o.inside = RenderInside{"r1", std::nullopt, std::nullopt, kDefaultEyeHeight};
        REQUIRE(code(o) == ErrorCode::InvalidValue);
        o = {};
        o.target = RenderTarget{"f1", 0.0, 0.0, 0.0};
        o.inside = RenderInside{"r1", std::nullopt, std::nullopt, kDefaultEyeHeight};
        REQUIRE(code(o) == ErrorCode::InvalidValue);
    }

    SECTION("distance and field of view") {
        RenderOptions o;
        o.distance = 5.0;
        REQUIRE(code(o) == ErrorCode::InvalidValue); // nothing to measure it from
        o.inside = RenderInside{"r1", std::nullopt, std::nullopt, kDefaultEyeHeight};
        REQUIRE(code(o) == ErrorCode::InvalidValue);
        o = {};
        o.frame = "i1";
        o.distance = kMinRenderDistance - 0.01;
        REQUIRE(code(o) == ErrorCode::InvalidValue);
        o.distance = kMaxRenderDistance + 1.0;
        REQUIRE(code(o) == ErrorCode::InvalidValue);
        o.distance = nan;
        REQUIRE(code(o) == ErrorCode::InvalidValue);
        o.distance = kMinRenderDistance;
        REQUIRE(code(o) == ErrorCode::None);
        o.distance.reset();
        o.fieldOfView = kMinFieldOfView - 1.0;
        REQUIRE(code(o) == ErrorCode::InvalidValue);
        o.fieldOfView = kMaxFieldOfView + 1.0;
        REQUIRE(code(o) == ErrorCode::InvalidValue);
        o.fieldOfView = nan;
        REQUIRE(code(o) == ErrorCode::InvalidValue);
        o.fieldOfView = kMaxFieldOfView;
        REQUIRE(code(o) == ErrorCode::None);
    }

    SECTION("a target that is not a number") {
        RenderOptions o;
        o.target = RenderTarget{"f1", nan, 0.0, 0.0};
        REQUIRE(code(o) == ErrorCode::InvalidValue);
    }

    SECTION("an inside view") {
        RenderOptions o;
        o.inside = RenderInside{"r1", std::nullopt, std::nullopt, 0.0};
        REQUIRE(code(o) == ErrorCode::InvalidValue);
        o.inside->eyeHeight = kDefaultCeilingHeight;
        REQUIRE(code(o) == ErrorCode::InvalidValue);
        o.inside->eyeHeight = nan;
        REQUIRE(code(o) == ErrorCode::InvalidValue);
        o.inside->eyeHeight = kDefaultEyeHeight;
        o.inside->x = 1.0; // y missing
        REQUIRE(code(o) == ErrorCode::InvalidValue);
        o.inside->x.reset();
        o.inside->y = 1.0;
        REQUIRE(code(o) == ErrorCode::InvalidValue);
        o.inside->x = 5.0; // outside the room
        o.inside->y = 5.0;
        REQUIRE(code(o) == ErrorCode::InvalidValue);
        o.inside->x = 0.05; // inside the wall, not on the floor
        o.inside->y = 2.0;
        REQUIRE(code(o) == ErrorCode::InvalidValue);
        o.inside->x = nan;
        o.inside->y = 2.0;
        REQUIRE(code(o) == ErrorCode::InvalidValue);
        o.inside->x = 2.0;
        o.inside->y = 2.0;
        REQUIRE(code(o) == ErrorCode::None);
    }

    SECTION("the tilt of an inside view has its own range") {
        RenderOptions o;
        o.inside = RenderInside{"r1", std::nullopt, std::nullopt, kDefaultEyeHeight};
        o.pitch = 61.0;
        REQUIRE(code(o) == ErrorCode::InvalidValue);
        o.pitch = -61.0;
        REQUIRE(code(o) == ErrorCode::InvalidValue);
        o.pitch = -60.0;
        REQUIRE(code(o) == ErrorCode::None);
        o.pitch = 0.0;
        REQUIRE(code(o) == ErrorCode::None);
        // Outside an inside view the orbit's own range still holds.
        o = {};
        o.frame = "i1";
        o.pitch = 0.0;
        REQUIRE(code(o) == ErrorCode::InvalidValue);
    }
}

TEST_CASE("a room whose walls do not close has no floor to stand on", "[render][camera]") {
    Project project = twoFloorProject();
    project.plan.floors[0].rooms.push_back(roomOf("r7", {"w1", "w2"}));
    CameraFixture f("camera-open-room", std::move(project));
    RenderOptions o;
    o.inside = RenderInside{"r7", std::nullopt, std::nullopt, kDefaultEyeHeight};
    REQUIRE(f.prepare(o).status.code == ErrorCode::InvalidValue);
}

TEST_CASE("the render answer carries the camera, show_only and sun", "[render][camera]") {
    CameraFixture f("camera-json", twoFloorProject());
    const SceneRenderer renderer = [](const RenderShot& shot, std::stop_token) {
        writePngHead(shot.temporaryPng, shot.plan.options.width, shot.plan.options.height);
        return Status{};
    };

    RenderOptions o;
    const RenderReport plain = renderBuilding(f.folder, f.project, o, renderer);
    requireOk(plain.status);
    const Json none = renderReportToJson(plain);
    REQUIRE(none.at("camera").is_null());
    REQUIRE(none.at("show_only").is_array());
    REQUIRE(none.at("show_only").empty());
    REQUIRE(none.contains("sun"));

    o.isolate = "i1";
    const RenderReport report = renderBuilding(f.folder, f.project, o, renderer);
    requireOk(report.status);
    REQUIRE(report.camera.has_value());
    REQUIRE(report.showOnly.size() == 4);
    const Json json = renderReportToJson(report);
    const Json& camera = json.at("camera");
    REQUIRE(camera.at("position").size() == 3);
    REQUIRE(camera.at("target").size() == 3);
    REQUIRE(camera.at("field_of_view") == kDefaultFieldOfView);
    REQUIRE(camera.at("target").at(0).get<double>() == Approx(2.0));
    REQUIRE(camera.at("target").at(1).get<double>() == Approx(-2.0));
    REQUIRE(camera.at("target").at(2).get<double>() == Approx(0.4));
    REQUIRE(json.at("show_only").at(0) == "sofa_i1");
    REQUIRE(json.at("show_only").at(3) == "f1_r1_Floor");

    RenderOptions inside;
    inside.inside = RenderInside{"r1", std::nullopt, std::nullopt, kDefaultEyeHeight};
    const Json look = renderReportToJson(renderBuilding(f.folder, f.project, inside, renderer));
    REQUIRE(look.at("camera").at("field_of_view") == kDefaultInsideFieldOfView);
    REQUIRE(look.at("yaw") == 0.0);
    REQUIRE(look.at("pitch") == 0.0);
}

#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildGeometry.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/Columns.h>
#include <plynth/core/Geometry.h>
#include <plynth/core/LogWalls.h>
#include <plynth/core/PartAssets.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/commands/OpeningCommands.h>
#include <plynth/core/commands/WallCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// The square with the room r1 inside its walls.
Project squareWithRoom()
{
    Project p = test::squareProjectWithWalls();
    Room room;
    room.id = "r1";
    room.walls = {"w1", "w2", "w3", "w4"};
    p.plan.floors[0].rooms.push_back(room);
    return p;
}

// A log cabin: the square with every wall a log wall with the given logs, a door on w1 and a window on w2.
Project logCabin(const LogWall& logs = LogWall{})
{
    Project p = squareWithRoom();
    for (const char* wall : {"w1", "w2", "w3", "w4"}) {
        SetWallKindCommand set(wall, WallKind::Log, std::nullopt, std::nullopt, logs);
        test::requireOk(set.apply(p));
    }
    AddOpeningCommand door(test::doorOn("w1", 2.0));
    test::requireOk(door.apply(p));
    Opening window;
    window.wall = "w2";
    window.offset = 2.0;
    window.type = OpeningType::Window;
    window.width = 1.2;
    window.height = 1.2;
    window.sill = 0.9;
    AddOpeningCommand addWindow(window);
    test::requireOk(addWindow.apply(p));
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

// The placements of one part and role on the first floor.
std::vector<PartAssetPlacement> placementsOf(const BuildPlan& plan, const Id& id, const std::string& role)
{
    std::vector<PartAssetPlacement> out;
    if (plan.partAssets.empty()) return out;
    for (const PartAssetPlacement& p : plan.partAssets[0]) {
        if (p.part == id && p.role == role) out.push_back(p);
    }
    return out;
}

// Whether the build plan lists a problem with this code about an object.
bool planHas(const BuildPlan& plan, const std::string& code, const Id& object)
{
    return std::any_of(plan.problems.begin(), plan.problems.end(),
                       [&](const BuildProblem& p) { return p.code == code && p.object == object; });
}

// The lowest and highest world x of every log of a part.
std::pair<double, double> sweepXRange(const BuildPart& part)
{
    double low = std::numeric_limits<double>::infinity();
    double high = -low;
    for (const PartSweep& sweep : part.sweeps) {
        for (const std::vector<Vec3>& section : sweep.sweep.sections) {
            for (const Vec3& p : section) {
                low = std::min(low, p.x);
                high = std::max(high, p.x);
            }
        }
    }
    return {low, high};
}

// The lowest and highest z of a sweep.
std::pair<double, double> sweepZRange(const PartSweep& sweep)
{
    double low = std::numeric_limits<double>::infinity();
    double high = -low;
    for (const std::vector<Vec3>& section : sweep.sweep.sections) {
        for (const Vec3& p : section) {
            low = std::min(low, p.z);
            high = std::max(high, p.z);
        }
    }
    return {low, high};
}

// How many points of a section lie at height z.
int pointsAt(const std::vector<Vec3>& section, double z)
{
    return static_cast<int>(std::count_if(section.begin(), section.end(), [z](const Vec3& p) { return std::fabs(p.z - z) < 1e-9; }));
}

// The height of the lowest roof covering or underside face above a world point. Empty when there is none.
std::optional<double> roofHeightAt(const BuildPlan& plan, double x, double y)
{
    std::optional<double> lowest;
    for (const RoofBuild& roof : plan.floors.at(0).roofs) {
        for (const RoofFace& face : roof.faces) {
            if (face.part != RoofPart::Underside && face.part != RoofPart::Covering) continue;
            std::vector<Vec2> flat;
            for (const Vec3& q : face.outline) flat.push_back({q.x, q.y});
            if (!insidePolygon({x, y}, flat)) continue;
            Vec3 n;
            for (std::size_t i = 0; i < face.outline.size(); ++i) {
                const Vec3& p = face.outline[i];
                const Vec3& q = face.outline[(i + 1) % face.outline.size()];
                n.x += (p.y - q.y) * (p.z + q.z);
                n.y += (p.z - q.z) * (p.x + q.x);
                n.z += (p.x - q.x) * (p.y + q.y);
            }
            if (std::fabs(n.z) < 1e-9) continue;
            const Vec3& a = face.outline[0];
            const double z = a.z - (n.x * (x - a.x) + n.y * (y - a.y)) / n.z;
            if (!lowest || z < *lowest) lowest = z;
        }
    }
    return lowest;
}

// A library with a corner post that fills the crossing of two default logs, and one far too big.
BuildAssetSource cornerLibrary()
{
    return [](std::string_view id) -> std::optional<BuildAssetState> {
        const std::filesystem::path path = "C:/library/items/kit/asset.blend";
        if (id == "corner_kit") return BuildAssetState{path, false, "", {}, ItemSize{0.85, 0.85, 3.0}};
        if (id == "huge_kit") return BuildAssetState{path, false, "", {}, ItemSize{20.0, 20.0, 20.0}};
        return std::nullopt;
    };
}

// A part asset naming a catalog id.
PartAsset kit(const std::string& id)
{
    PartAsset a;
    a.id = id;
    a.size = {0.85, 0.85, 3.0};
    return a;
}

// The log values with one change, checked under the path "/l".
Status checkedWith(const std::function<void(LogWall&)>& change)
{
    LogWall l;
    change(l);
    return checkLogWallValues(l, "/l");
}

}

TEST_CASE("the log wall defaults are valid", "[core][logwall][contract433]")
{
    CHECK(checkLogWallValues(LogWall{}, "").ok());
    CHECK(LogWall{}.profile == "round");
    CHECK(findLogProfile("No Such") == nullptr);
    CHECK(findLogNotch("No Such") == nullptr);
}

TEST_CASE("log wall values out of range are refused with where they are", "[core][logwall]")
{
    CHECK(checkedWith([](LogWall& l) { l.profile = "Not Valid"; }).where == "/l/profile");
    CHECK(checkedWith([](LogWall& l) { l.size = 0.05; }).where == "/l/size");
    CHECK(checkedWith([](LogWall& l) { l.size = 0.7; }).where == "/l/size");
    CHECK(checkedWith([](LogWall& l) { l.overhang = -0.1; }).where == "/l/overhang");
    CHECK(checkedWith([](LogWall& l) { l.overhang = 0.0; }).ok());
    CHECK(checkedWith([](LogWall& l) { l.notch = ""; }).where == "/l/notch");
    CHECK(checkedWith([](LogWall& l) { l.material = "a b"; }).where == "/l/material");
    CHECK(checkedWith([](LogWall& l) { l.profile = "hexagonal"; }).ok());
}

TEST_CASE("the built in log profiles and notches are registered", "[core][logwall]")
{
    for (const char* id : {"round", "square", "d_shaped"}) {
        INFO(id);
        const LogProfile* profile = findLogProfile(id);
        REQUIRE(profile);
        const std::vector<Vec2> section = profile->section(0.3);
        REQUIRE(section.size() >= 4);
        CHECK(signedArea(section) > 0.0);
        for (const Vec2& p : section) {
            CHECK(p.x >= -0.15 - 1e-9);
            CHECK(p.x <= 0.15 + 1e-9);
            CHECK(p.y >= -1e-9);
            CHECK(p.y <= 0.3 + 1e-9);
        }
    }
    CHECK(findLogProfile("round")->section(0.3).size() >= 24);
    REQUIRE(findLogNotch("saddle"));
    REQUIRE(findLogNotch("dovetail"));
    REQUIRE(findLogNotch("butt"));
    CHECK(findLogNotch("saddle")->crosses());
    CHECK_FALSE(findLogNotch("dovetail")->crosses());
    CHECK_FALSE(findLogNotch("butt")->crosses());
    CHECK(allLogProfiles().front()->id() == "round");
    CHECK(allLogNotches().front()->id() == "saddle");
    CHECK_FALSE(registerLogProfile(nullptr));
    CHECK_FALSE(registerLogNotch(nullptr));
}

TEST_CASE("setting a wall to log gives it logs and their thickness, and switching back drops them",
          "[core][logwall][commands]")
{
    Project p = test::squareProjectWithWalls();
    const Plan before = p.plan;
    SetWallKindCommand set("w1", WallKind::Log);
    test::requireOk(set.apply(p));
    const Wall& wall = p.plan.floors[0].walls[0];
    CHECK(wall.kind == WallKind::Log);
    REQUIRE(wall.log.has_value());
    CHECK(*wall.log == LogWall{});
    CHECK(wall.thickness == Approx(0.25));
    CHECK_FALSE(isSolidWall(wall));
    CHECK(wallBuildsOwnOpenings(wall));
    test::requirePlanValid(p.plan);
    set.undo(p);
    CHECK(p.plan == before);

    LogWall logs;
    logs.size = 0.3;
    logs.profile = "square";
    test::requireOk(SetWallKindCommand("w1", WallKind::Log, std::nullopt, std::nullopt, logs).apply(p));
    CHECK(p.plan.floors[0].walls[0].thickness == Approx(0.3));
    SetWallKindCommand back("w1", WallKind::Solid);
    test::requireOk(back.apply(p));
    CHECK_FALSE(p.plan.floors[0].walls[0].log.has_value());
    test::requirePlanValid(p.plan);
    back.undo(p);
    CHECK(p.plan.floors[0].walls[0].log == logs);

    CHECK(SetWallKindCommand("w2", WallKind::Solid, std::nullopt, std::nullopt, LogWall{}).apply(p).code == ErrorCode::InvalidValue);
    LogWall bad;
    bad.size = 2.0;
    CHECK(SetWallKindCommand("w2", WallKind::Log, std::nullopt, std::nullopt, bad).apply(p).code == ErrorCode::InvalidValue);
}

TEST_CASE("a log cabin builds logs course by course, cut at its door and window", "[core][logwall]")
{
    const Project p = logCabin();
    const BuildPlan plan = makeBuildPlan(p, {});
    for (const WallSolid& solid : plan.floors[0].wallSolids) {
        for (const WallEdge& edge : solid.outline.edges) {
            if (edge.side) CHECK(edge.wall.empty());
        }
    }
    for (const char* wall : {"w1", "w2", "w3", "w4"}) {
        INFO(wall);
        const BuildPart* part = partOf(plan, wall, "log_wall");
        REQUIRE(part != nullptr);
        CHECK(part->object == std::string("f1_") + wall + "_Logs");
        CHECK(part->uv == PartUv::Along);
        CHECK_FALSE(part->sweeps.empty());
        CHECK(part->collision.size() >= part->sweeps.size());
        for (const PartSweep& sweep : part->sweeps) CHECK(sweep.slot.rfind("Logs", 0) == 0);
    }

    // w1 has 12 courses of 0.25; the door 2.1 high cuts the lowest 9 in two, and a sawn log fills the ninth over it.
    const BuildPart* front = partOf(plan, "w1", "log_wall");
    CHECK(front->sweeps.size() == 22);
    CHECK(front->faces.empty());
    for (const PartSweep& sweep : front->sweeps) {
        for (const std::vector<Vec3>& section : sweep.sweep.sections) {
            for (const Vec3& point : section) {
                const bool inDoor = point.x > 1.55 + 1e-6 && point.x < 2.45 - 1e-6 && point.z < 2.1 - 1e-6;
                CHECK_FALSE(inDoor);
            }
        }
    }
    // Saddle notches: the logs cross the corners and stick out 0.3 past the other wall's logs.
    const auto [low, high] = sweepXRange(*front);
    CHECK(low == Approx(-0.425));
    CHECK(high == Approx(4.425));

    // w2 runs along y, so its courses start half a log up: 13 of them, 5 cut by the window, with a sawn log under
    // its sill and one over its head.
    const BuildPart* side = partOf(plan, "w2", "log_wall");
    CHECK(side->sweeps.size() == 20);
    double lowest = std::numeric_limits<double>::infinity();
    for (const PartSweep& sweep : side->sweeps) {
        for (const Vec3& point : sweep.sweep.sections.front()) lowest = std::min(lowest, point.z);
    }
    CHECK(lowest == Approx(0.0).margin(1e-9));

    for (const OpeningBuild& opening : plan.floors[0].openings) CHECK(opening.uncut);
    for (const BuildProblem& problem : plan.problems) CHECK(problem.code.rfind("log_", 0) != 0);

    test::TempDir tmp("log-cabin-job");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("butt joints run one wall through each corner and stop the other against it", "[core][logwall]")
{
    LogWall logs;
    logs.notch = "butt";
    const Project p = logCabin(logs);
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* front = partOf(plan, "w1", "log_wall");
    REQUIRE(front);
    const auto [low, high] = sweepXRange(*front);
    CHECK(low == Approx(-0.125));
    CHECK(high == Approx(4.125));
    // w3 runs from (4, 4) to (0, 4): it stops against w2, which owns that corner, and runs through the corner it owns.
    const BuildPart* farWall = partOf(plan, "w3", "log_wall");
    REQUIRE(farWall);
    const auto [farLow, farHigh] = sweepXRange(*farWall);
    CHECK(farLow == Approx(-0.125));
    CHECK(farHigh == Approx(3.875));
}

TEST_CASE("a curved log wall is followed by its logs", "[core][logwall]")
{
    Project p = squareWithRoom();
    p.plan.floors[0].walls[0].bulge = -0.5;
    test::requireOk(SetWallKindCommand("w1", WallKind::Log).apply(p));
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* part = partOf(plan, "w1", "log_wall");
    REQUIRE(part);
    REQUIRE_FALSE(part->sweeps.empty());
    CHECK(part->sweeps.front().sweep.sections.size() > 2);
}

TEST_CASE("a plan without log walls builds no logs and lists no log kind", "[core][logwall]")
{
    const Project p = squareWithRoom();
    const BuildPlan plan = makeBuildPlan(p, {});
    for (const BuildPart& part : plan.floorParts.at(0)) CHECK(part.kind != "log_wall");
    for (const PartMaker* maker : allPartMakers()) {
        if (maker->id() == "log_walls") CHECK_FALSE(maker->listedFor(p));
    }
    CHECK_FALSE(planToJson(p.plan)["floors"][0]["walls"][0].contains("log"));
}

TEST_CASE("a log wall round trips through the plan file", "[core][logwall][json]")
{
    LogWall logs;
    logs.profile = "d_shaped";
    logs.notch = "dovetail";
    logs.material = "pine";
    const Project p = logCabin(logs);
    const PlanRead read = planFromJson(planToJson(p.plan));
    test::requireOk(read.status);
    CHECK(read.plan == p.plan);
}

TEST_CASE("the log corners take their asset in place of the crossing", "[core][logwall][partasset][build]")
{
    Project p = logCabin();
    const std::vector<PartAssetRoleOf> roles = partAssetRolesFor(p.plan, "w1");
    CHECK(std::any_of(roles.begin(), roles.end(), [](const PartAssetRoleOf& r) { return r.role.role == "corner"; }));
    std::optional<PartAsset>* field = partAssetField(p.plan, "w1", "corner");
    REQUIRE(field);
    *field = kit("corner_kit");
    const BuildPlan swapped = makeBuildPlan(p, cornerLibrary());
    const std::vector<PartAssetPlacement> placed = placementsOf(swapped, "w1", "corner");
    REQUIRE(placed.size() == 2);
    CHECK(placed[0].kind == "log_wall");
    CHECK(placed[0].build.asset == "corner_kit");
    CHECK(placed[0].object.find("w1_Corner_01") != std::string::npos);
    CHECK_FALSE(planHas(swapped, "part_asset_cannot_fit", "w1"));
    CHECK_FALSE(planHas(swapped, "missing_asset", "w1"));
    const BuildPart* front = partOf(swapped, "w1", "log_wall");
    REQUIRE(front);
    const auto [low, high] = sweepXRange(*front);
    CHECK(low == Approx(0.425));
    CHECK(high == Approx(3.575));

    test::TempDir tmp("log-corner-swap");
    const Json job = makeBuildJob(p, swapped, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    CHECK(job["params"]["floors"][0].contains("part_assets"));
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("the log corners fall back to Plynth's crossing when the asset is missing or cannot fit",
          "[core][logwall][partasset][build]")
{
    Project p = logCabin();
    const BuildPlan bare = makeBuildPlan(p, cornerLibrary());
    for (const std::string asset : {"gone", "huge_kit"}) {
        INFO(asset);
        *partAssetField(p.plan, "w1", "corner") = kit(asset);
        const BuildPlan fallen = makeBuildPlan(p, cornerLibrary());
        CHECK(planHas(fallen, asset == "gone" ? "missing_asset" : "part_asset_cannot_fit", "w1"));
        CHECK(placementsOf(fallen, "w1", "corner").empty());
        CHECK(fallen.floorParts == bare.floorParts);
    }
    *partAssetField(p.plan, "w1", "corner") = kit("corner_kit");
    CHECK(makeBuildPlan(p, {}).floorParts == bare.floorParts);
}

TEST_CASE("the course over a door and under a window sill is a sawn log, not a flat block", "[core][logwall]")
{
    const Project p = logCabin();
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* front = partOf(plan, "w1", "log_wall");
    REQUIRE(front);
    CHECK(front->faces.empty());
    // The door runs from x 1.55 to 2.45 and is 2.1 high; the course over it runs from 2.0 to 2.25.
    int overDoor = 0;
    for (const PartSweep& sweep : front->sweeps) {
        const auto [low, high] = sweepZRange(sweep);
        if (low < 2.1 - 1e-6 || low > 2.1 + 1e-6) continue;
        ++overDoor;
        CHECK(high == Approx(2.25));
        CHECK(sweep.sweep.sections.front().size() > 4);
        CHECK(pointsAt(sweep.sweep.sections.front(), low) >= 2);
        BuildPart alone;
        alone.sweeps.push_back(sweep);
        const auto [xLow, xHigh] = sweepXRange(alone);
        CHECK(xLow == Approx(1.55).margin(1e-6));
        CHECK(xHigh == Approx(2.45).margin(1e-6));
    }
    CHECK(overDoor == 1);

    // The window on w2 has its sill at 0.9 and its head at 2.1, inside the courses 0.875 to 1.125 and 1.875 to 2.125.
    const BuildPart* side = partOf(plan, "w2", "log_wall");
    REQUIRE(side);
    CHECK(side->faces.empty());
    bool underSill = false;
    bool overHead = false;
    for (const PartSweep& sweep : side->sweeps) {
        const auto [low, high] = sweepZRange(sweep);
        if (std::fabs(low - 0.875) < 1e-6 && std::fabs(high - 0.9) < 1e-6) underSill = pointsAt(sweep.sweep.sections.front(), high) >= 2;
        if (std::fabs(low - 2.1) < 1e-6 && std::fabs(high - 2.125) < 1e-6) overHead = pointsAt(sweep.sweep.sections.front(), low) >= 2;
    }
    CHECK(underSill);
    CHECK(overHead);
}

TEST_CASE("the half logs at the foot and top of a wall sit flat and stop against the crossing logs", "[core][logwall]")
{
    const Project p = logCabin();
    const BuildPlan plan = makeBuildPlan(p, {});
    const BuildPart* side = partOf(plan, "w2", "log_wall");
    REQUIRE(side);
    int foot = 0;
    int top = 0;
    for (const PartSweep& sweep : side->sweeps) {
        const auto [low, high] = sweepZRange(sweep);
        const bool atFoot = std::fabs(low) < 1e-9 && std::fabs(high - 0.125) < 1e-9;
        const bool atTop = std::fabs(low - 2.875) < 1e-9 && std::fabs(high - 3.0) < 1e-9;
        if (!atFoot && !atTop) continue;
        (atFoot ? foot : top) += 1;
        for (const std::vector<Vec3>& section : sweep.sweep.sections) {
            CHECK(pointsAt(section, atFoot ? 0.0 : 3.0) >= 2);
            for (const Vec3& point : section) {
                // w2 runs from (4, 0) to (4, 4); the logs of w1 and w3 it crosses are 0.25 thick.
                const Vec2 at = worldToPlan({point.x, point.y});
                CHECK(at.y >= 0.125 - 1e-6);
                CHECK(at.y <= 3.875 + 1e-6);
            }
        }
    }
    CHECK(foot == 1);
    CHECK(top == 1);
    // The full logs of w1 still cross the corners at the foot.
    const auto [low, high] = sweepXRange(*partOf(plan, "w1", "log_wall"));
    CHECK(low == Approx(-0.425));
    CHECK(high == Approx(4.425));
}

TEST_CASE("log ends under a pitched roof stop flush where they would run into its eaves", "[core][logwall]")
{
    Project p = logCabin();
    p.plan.roof.type = "gable";
    p.plan.roof.pitch = 40.0;
    p.plan.roof.overhang = 0.6;
    const BuildPlan plan = makeBuildPlan(p, {});
    bool underside = false;
    for (const RoofBuild& roof : plan.floors.at(0).roofs) {
        for (const RoofFace& face : roof.faces) underside = underside || face.part == RoofPart::Underside;
    }
    REQUIRE(underside);
    int outsideWalls = 0;
    for (const char* wall : {"w1", "w2", "w3", "w4"}) {
        INFO(wall);
        const BuildPart* part = partOf(plan, wall, "log_wall");
        REQUIRE(part);
        for (const PartSweep& sweep : part->sweeps) {
            for (const std::vector<Vec3>& section : sweep.sweep.sections) {
                for (const Vec3& point : section) {
                    const Vec2 at = worldToPlan({point.x, point.y});
                    const bool outside = at.x < -0.125 - 1e-6 || at.x > 4.125 + 1e-6 || at.y < -0.125 - 1e-6 || at.y > 4.125 + 1e-6;
                    if (!outside) continue;
                    ++outsideWalls;
                    const std::optional<double> roof = roofHeightAt(plan, point.x, point.y);
                    if (roof) CHECK(point.z <= *roof + 1e-6);
                }
            }
        }
    }
    // The lower courses still stick out at the corners.
    CHECK(outsideWalls > 0);
    const auto [low, high] = sweepXRange(*partOf(plan, "w1", "log_wall"));
    CHECK(low == Approx(-0.425));
    CHECK(high == Approx(4.425));
}

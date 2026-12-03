#include "BuildFixtures.h"
#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BayWindows.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/PartAssets.h>
#include <plynth/core/StairCores.h>
#include <plynth/core/commands/BayWindowCommands.h>
#include <plynth/core/commands/OpeningCommands.h>
#include <plynth/core/commands/WallCommands.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace plynth;

namespace {

// A library with one asset sized for each 0.4.2 part, and one far too big for any of them.
BuildAssetSource kitLibrary()
{
    return [](std::string_view id) -> std::optional<BuildAssetState> {
        const std::filesystem::path path = "C:/library/items/kit/asset.blend";
        const auto sized = [&](double w, double d, double h) { return BuildAssetState{path, false, "", {}, ItemSize{w, d, h}}; };
        if (id == "bay_kit") return sized(2.4, 0.8, 2.4);
        if (id == "corner_post_kit") return sized(0.12, 0.12, 1.2);
        if (id == "mullion_kit") return sized(0.05, 0.15, 2.9);
        if (id == "panel_kit") return sized(1.3, 0.02, 2.9);
        if (id == "lift_door_kit") return sized(0.9, 0.15, 2.1);
        if (id == "car_kit") return sized(2.0, 2.0, 2.4);
        if (id == "huge_kit") return sized(20.0, 20.0, 20.0);
        return std::nullopt;
    };
}

// A part asset naming a catalog id.
PartAsset kit(const std::string& id)
{
    PartAsset a;
    a.id = id;
    a.size = {1.0, 1.0, 1.0};
    return a;
}

// The square with its inner faces in room r1.
Project squareWithRoom()
{
    Project p = test::squareProjectWithWalls();
    Room room;
    room.id = "r1";
    room.walls = {"w1", "w2", "w3", "w4"};
    p.plan.floors[0].rooms.push_back(room);
    return p;
}

// Three floors with the square room on the first and nothing on the others, and a lift east of the square.
Project withLift()
{
    Project p = test::buildProject();
    p.plan.floors[0].items.clear();
    p.plan.floors[0].openings.clear();
    for (const char* id : {"f2", "f3"}) {
        Floor f;
        f.id = id;
        f.name = id;
        p.plan.floors.push_back(f);
    }
    StairCore c;
    c.id = "sk1";
    c.outline = rectangleOutline(6.0, 0.0, 3.0, 3.0);
    c.fromFloor = "f1";
    c.toFloor = "f3";
    c.doorEdge = *doorEdgeForSide(c.outline, "south");
    c.kind = CoreKind::Lift;
    p.plan.stairCores.push_back(c);
    return p;
}

// The part with an id and a kind on the first floor. Null when there is none.
const BuildPart* partOf(const BuildPlan& plan, const Id& id, const std::string& kind)
{
    for (const BuildPart& part : plan.floorParts.at(0)) {
        if (part.id == id && part.kind == kind) return &part;
    }
    return nullptr;
}

// The placements of one part and role on a floor.
std::vector<PartAssetPlacement> placementsOf(const BuildPlan& plan, std::size_t floor, const Id& id, const std::string& role)
{
    std::vector<PartAssetPlacement> out;
    if (floor >= plan.partAssets.size()) return out;
    for (const PartAssetPlacement& p : plan.partAssets[floor]) {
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

// Whether the build plan lists any part asset problem.
bool anyAssetProblem(const BuildPlan& plan)
{
    return std::any_of(plan.problems.begin(), plan.problems.end(), [](const BuildProblem& p) {
        return p.code == "missing_asset" || p.code == "asset_broken" || p.code == "asset_unmeasured" ||
               p.code == "part_asset_cannot_fit";
    });
}

// One 0.4.2 part role in a project: the part's id, kind and role, whether Plynth's part is a build part of core, whether
// the asset takes all of it (otherwise only some of its prisms), and the floors that get a placement.
struct Case {
    std::string name;
    Project project;
    Id id;
    std::string kind;
    std::string role;
    std::string asset;
    bool plynthPart = true;
    bool removed = false;
    std::vector<std::size_t> floors{0};
};

// Every 0.4.2 part role that takes an asset, each in a project it builds in.
std::vector<Case> cases()
{
    std::vector<Case> out;
    {
        Project p = test::squareProjectWithWalls();
        BayWindow bay = defaultBayWindow("w1", 2.0);
        bay.side = WallSide::Left;
        AddBayWindowCommand add("f1", bay);
        test::requireOk(add.apply(p));
        Case c{"bay window", p, add.newBayWindowId(), "bay_window", "bay", "bay_kit"};
        c.removed = true;
        out.push_back(std::move(c));
    }
    {
        Project p = test::squareProjectWithWalls();
        CornerWindow w;
        w.point = "p2";
        w.post = 0.12;
        AddCornerWindowCommand add(w);
        test::requireOk(add.apply(p));
        const Id owner = std::min(add.firstId(), add.secondId());
        Case c{"corner post", p, owner, "corner_post", "corner_post", "corner_post_kit"};
        c.plynthPart = false;
        out.push_back(std::move(c));
    }
    for (const char* role : {"mullion", "panel"}) {
        Project p = squareWithRoom();
        SetWallKindCommand set("w1", WallKind::Curtain, std::nullopt, std::nullopt);
        test::requireOk(set.apply(p));
        out.push_back(Case{std::string("curtain wall ") + role, p, "w1", "curtain_wall", role, std::string(role) + "_kit"});
    }
    {
        Case c{"lift door", withLift(), "sk1", "lift_shaft", "lift_door", "lift_door_kit"};
        c.floors = {0, 1, 2};
        out.push_back(std::move(c));
    }
    out.push_back(Case{"lift car", withLift(), "sk1", "lift_shaft", "car", "car_kit"});
    return out;
}

// The asset field of a case's role.
std::optional<PartAsset>& fieldOf(Case& c)
{
    std::optional<PartAsset>* field = partAssetField(c.project.plan, c.id, c.role);
    REQUIRE(field);
    return *field;
}

}

TEST_CASE("each 0.4.2 part takes its asset in place of Plynth's part", "[core][partasset][build]")
{
    for (Case c : cases()) {
        INFO(c.name);
        const BuildPlan bare = makeBuildPlan(c.project, kitLibrary());
        for (const std::size_t floor : c.floors) CHECK(placementsOf(bare, floor, c.id, c.role).empty());
        const BuildPart* plain = partOf(bare, c.id, c.kind);
        if (c.plynthPart) REQUIRE(plain != nullptr);

        fieldOf(c) = kit(c.asset);
        const BuildPlan swapped = makeBuildPlan(c.project, kitLibrary());
        CHECK_FALSE(anyAssetProblem(swapped));
        for (const std::size_t floor : c.floors) {
            INFO(floor);
            const std::vector<PartAssetPlacement> placed = placementsOf(swapped, floor, c.id, c.role);
            REQUIRE_FALSE(placed.empty());
            CHECK(placed[0].kind == c.kind);
            CHECK(placed[0].build.asset == c.asset);
            CHECK(placed[0].object.find(c.id + "_" + partAssetRoleWord(c.role) + "_01") != std::string::npos);
        }
        if (c.plynthPart) {
            const BuildPart* part = partOf(swapped, c.id, c.kind);
            if (c.removed) {
                CHECK(part == nullptr);
            } else {
                REQUIRE(part != nullptr);
                CHECK(part->prisms.size() < plain->prisms.size());
            }
        }
        CHECK(std::any_of(swapped.assets.begin(), swapped.assets.end(), [&](const BuildAsset& a) { return a.id == c.asset; }));

        test::TempDir tmp("partasset-kind-042");
        const Json job = makeBuildJob(c.project, swapped, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
        for (const std::size_t floor : c.floors) CHECK(job["params"]["floors"][floor].contains("part_assets"));
        const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
        INFO(problem);
        CHECK(problem.empty());
    }
}

TEST_CASE("each 0.4.2 part falls back to Plynth's part when its asset is missing", "[core][partasset][build]")
{
    for (Case c : cases()) {
        INFO(c.name);
        const BuildPlan bare = makeBuildPlan(c.project, kitLibrary());
        fieldOf(c) = kit("gone");
        const BuildPlan fallen = makeBuildPlan(c.project, kitLibrary());
        CHECK(planHas(fallen, "missing_asset", c.id));
        for (const std::size_t floor : c.floors) CHECK(placementsOf(fallen, floor, c.id, c.role).empty());
        if (c.plynthPart) {
            const BuildPart* own = partOf(fallen, c.id, c.kind);
            const BuildPart* plain = partOf(bare, c.id, c.kind);
            REQUIRE(own);
            REQUIRE(plain);
            CHECK(*own == *plain);
        }

        test::TempDir tmp("partasset-kind-042-gone");
        const Json job = makeBuildJob(c.project, fallen, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
        for (const std::size_t floor : c.floors) CHECK_FALSE(job["params"]["floors"][floor].contains("part_assets"));
    }
}

TEST_CASE("each 0.4.2 part falls back to Plynth's part when its asset cannot fit", "[core][partasset][build]")
{
    for (Case c : cases()) {
        INFO(c.name);
        const BuildPlan bare = makeBuildPlan(c.project, kitLibrary());
        fieldOf(c) = kit("huge_kit");
        const BuildPlan fallen = makeBuildPlan(c.project, kitLibrary());
        CHECK(planHas(fallen, "part_asset_cannot_fit", c.id));
        for (const std::size_t floor : c.floors) CHECK(placementsOf(fallen, floor, c.id, c.role).empty());
        if (c.plynthPart) {
            const BuildPart* own = partOf(fallen, c.id, c.kind);
            const BuildPart* plain = partOf(bare, c.id, c.kind);
            REQUIRE(own);
            REQUIRE(plain);
            CHECK(*own == *plain);
        }
    }
}

TEST_CASE("each 0.4.2 part with an asset builds as before without a library", "[core][partasset][build]")
{
    for (Case c : cases()) {
        INFO(c.name);
        const BuildPlan before = makeBuildPlan(c.project, {});
        fieldOf(c) = kit(c.asset);
        const BuildPlan after = makeBuildPlan(c.project, {});
        CHECK(after.floorParts == before.floorParts);
        CHECK(after.siteParts == before.siteParts);
        for (const std::vector<PartAssetPlacement>& list : after.partAssets) CHECK(list.empty());
    }
}

TEST_CASE("the 0.4.2 parts offer their roles to the generic part asset command", "[core][partasset]")
{
    for (Case c : cases()) {
        INFO(c.name);
        const std::vector<PartAssetRoleOf> roles = partAssetRolesFor(c.project.plan, c.id);
        CHECK(std::any_of(roles.begin(), roles.end(), [&](const PartAssetRoleOf& r) { return r.role.role == c.role; }));
    }
}

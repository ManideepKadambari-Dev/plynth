#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/PartAssets.h>
#include <plynth/core/Ruins.h>
#include <plynth/core/commands/PartAssetCommands.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace plynth;

namespace {

// A 10 by 8 metre house of one room as a ruin at amount 1 with the given rubble asset.
Project ruinWithAsset(const std::optional<PartAsset>& asset)
{
    Project p = makeNewProject();
    Floor& f = p.plan.floors[0];
    f.points = {{"p1", 0.0, 0.0, 0.0}, {"p2", 10.0, 0.0, 0.0}, {"p3", 10.0, 8.0, 0.0}, {"p4", 0.0, 8.0, 0.0}};
    const char* ends[4][2] = {{"p1", "p2"}, {"p2", "p3"}, {"p3", "p4"}, {"p4", "p1"}};
    Room room;
    room.id = "r1";
    for (int i = 0; i < 4; ++i) {
        Wall wall;
        wall.id = "w" + std::to_string(i + 1);
        wall.from = ends[i][0];
        wall.to = ends[i][1];
        wall.thickness = 0.2;
        f.walls.push_back(wall);
        room.walls.push_back(wall.id);
    }
    f.rooms = {room};
    Ruin ruin;
    ruin.seed = 3;
    ruin.amount = 1.0;
    ruin.rubbleAsset = asset;
    p.plan.ruin = ruin;
    return p;
}

// A rubble asset of the given size.
PartAsset heapAsset(double width, double depth, double height)
{
    PartAsset asset;
    asset.id = "heap";
    asset.size = {width, depth, height};
    return asset;
}

// A library that has the asset "heap", measured at the given size.
BuildAssetSource libraryWithHeap(const ItemSize& size)
{
    return [size](std::string_view id) -> std::optional<BuildAssetState> {
        if (id != "heap") return std::nullopt;
        BuildAssetState state;
        state.blendFile = "D:/Library/assets/items/heap/asset.blend";
        state.size = size;
        return state;
    };
}

// The rubble part of the first floor, or null.
const BuildPart* rubbleOf(const BuildPlan& plan)
{
    for (const BuildPart& part : plan.floorParts.at(0)) {
        if (part.kind == "rubble") return &part;
    }
    return nullptr;
}

// Whether the build plan lists a problem with this code about the ruin's rubble.
bool hasProblem(const BuildPlan& plan, const std::string& code)
{
    return std::any_of(plan.problems.begin(), plan.problems.end(),
                       [&](const BuildProblem& p) { return p.code == code && p.object == "ruin"; });
}

}

TEST_CASE("the ruin host offers the rubble role on the part id ruin", "[core][ruin][partasset]")
{
    const PartAssetHost* host = nullptr;
    for (const PartAssetHost* h : allPartAssetHosts()) {
        if (h->id() == "ruin") host = h;
    }
    REQUIRE(host != nullptr);
    const std::vector<PartAssetRole> roles = host->roles();
    REQUIRE(roles.size() == 1);
    CHECK(roles[0].role == "rubble");
    CHECK(roles[0].fit == PartAssetFit::Scatter);

    const Project p = ruinWithAsset(std::nullopt);
    CHECK(partAssetHostFor(p.plan, "ruin") == host);
    CHECK(partAssetField(p.plan, "ruin", "rubble") != nullptr);
    CHECK(partAssetField(p.plan, "ruin", "glass") == nullptr);
    Project whole = p;
    whole.plan.ruin.reset();
    CHECK(partAssetField(whole.plan, "ruin", "rubble") == nullptr);
}

TEST_CASE("the generic part asset command puts a rubble asset on the ruin and takes it off", "[core][ruin][partasset]")
{
    Project p = ruinWithAsset(std::nullopt);
    SetPartAssetCommand set("ruin", "rubble", heapAsset(1.2, 0.6, 0.4));
    test::requireOk(set.apply(p));
    REQUIRE(p.plan.ruin->rubbleAsset);
    CHECK(p.plan.ruin->rubbleAsset->id == "heap");
    test::requireOk(checkPlan(p.plan));
    set.undo(p);
    CHECK_FALSE(p.plan.ruin->rubbleAsset);
    CHECK(SetPartAssetCommand("ruin", "glass", heapAsset(1.0, 1.0, 1.0)).apply(p).code == ErrorCode::NotFound);
}

TEST_CASE("a rubble asset replaces every heap", "[core][ruin][partasset]")
{
    const Project p = ruinWithAsset(heapAsset(1.2, 0.6, 0.4));
    const std::size_t heaps = ruinFloor(p, 0, floorElevations(p.plan)).heaps.size();
    REQUIRE(heaps > 0);
    const BuildPlan plan = makeBuildPlan(p, libraryWithHeap({1.2, 0.6, 0.4}));
    CHECK(rubbleOf(plan) == nullptr);
    REQUIRE(plan.partAssets.size() == 1);
    std::size_t placed = 0;
    for (const PartAssetPlacement& placement : plan.partAssets[0]) {
        if (placement.role != "rubble") continue;
        ++placed;
        CHECK(placement.part == "ruin");
        CHECK(placement.kind == "rubble");
        CHECK(placement.build.asset == "heap");
    }
    CHECK(placed == heaps);
    CHECK(plan.partAssets[0].front().object == "f1_ruin_Rubble_01");
    CHECK_FALSE(hasProblem(plan, "part_asset_cannot_fit"));
}

TEST_CASE("a rubble asset that cannot fit leaves Plynth's heaps", "[core][ruin][partasset]")
{
    const Project p = ruinWithAsset(heapAsset(10.0, 10.0, 10.0));
    const BuildPlan plan = makeBuildPlan(p, libraryWithHeap({10.0, 10.0, 10.0}));
    CHECK(rubbleOf(plan) != nullptr);
    CHECK(plan.partAssets[0].empty());
    CHECK(hasProblem(plan, "part_asset_cannot_fit"));
}

TEST_CASE("a rubble asset the library lacks leaves Plynth's heaps", "[core][ruin][partasset]")
{
    PartAsset missing = heapAsset(1.2, 0.6, 0.4);
    missing.id = "gone";
    const Project p = ruinWithAsset(missing);
    const BuildPlan plan = makeBuildPlan(p, libraryWithHeap({1.2, 0.6, 0.4}));
    CHECK(rubbleOf(plan) != nullptr);
    CHECK(plan.partAssets[0].empty());
    CHECK(hasProblem(plan, "missing_asset"));
}

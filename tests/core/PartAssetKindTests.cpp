#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/NewProject.h>
#include <plynth/core/PartAssets.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// A library with one asset sized for each 0.4.0 part kind of the fixtures below.
BuildAssetSource kitLibrary()
{
    return [](std::string_view id) -> std::optional<BuildAssetState> {
        const std::filesystem::path path = "C:/library/items/kit/asset.blend";
        const auto sized = [&](double w, double d, double h) { return BuildAssetState{path, false, "", {}, ItemSize{w, d, h}}; };
        if (id == "column_kit") return sized(0.3, 0.3, 2.6);
        if (id == "awning_kit") return sized(4.2, 1.3, 0.7);
        if (id == "pergola_kit") return sized(4.0, 3.0, 3.0);
        if (id == "post_kit") return sized(0.15, 0.15, 2.6);
        if (id == "band_kit") return sized(1.0, 0.1, 0.2);
        if (id == "surround_kit") return sized(1.5, 0.25, 1.5);
        if (id == "frame_kit") return sized(2.0, 0.6, 3.0);
        if (id == "grating_kit") return sized(2.0, 2.0, 0.04);
        if (id == "door_kit") return sized(0.9, 0.05, 2.1);
        if (id == "shop_kit") return sized(2.4, 0.05, 2.4);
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

// The square with its inner faces in room r1, so only the outer faces look into no room.
Project squareWithRoom()
{
    Project p = test::squareProjectWithWalls();
    Room room;
    room.id = "r1";
    room.walls = {"w1", "w2", "w3", "w4"};
    p.plan.floors[0].rooms.push_back(room);
    return p;
}

// A floor with a closed rectangle of walls 0.2 thick and a room inside.
Floor boxFloor(const std::string& id, const std::string& prefix, double size, double ceiling)
{
    Floor f;
    f.id = id;
    f.name = "Floor " + id;
    f.ceilingHeight = ceiling;
    f.points = {{prefix + "p1", 0.0, 0.0, 0.0}, {prefix + "p2", size, 0.0, 0.0}, {prefix + "p3", size, size, 0.0}, {prefix + "p4", 0.0, size, 0.0}};
    for (int i = 0; i < 4; ++i) {
        Wall w;
        w.id = prefix + "w" + std::to_string(i + 1);
        w.from = prefix + "p" + std::to_string(i + 1);
        w.to = prefix + "p" + std::to_string((i + 1) % 4 + 1);
        w.thickness = 0.2;
        f.walls.push_back(w);
    }
    Room r;
    r.id = prefix + "r1";
    r.walls = {prefix + "w1", prefix + "w2", prefix + "w3", prefix + "w4"};
    f.rooms.push_back(r);
    return f;
}

// The part with an id and a kind on a floor, or on the site when floor is past the last. Null when there is none.
const BuildPart* partOf(const BuildPlan& plan, std::size_t floor, const Id& id, const std::string& kind)
{
    const std::vector<BuildPart>& parts = floor < plan.floorParts.size() ? plan.floorParts[floor] : plan.siteParts;
    for (const BuildPart& part : parts) {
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

// One 0.4.0 part kind in a project: the project, the part's id, kind and role, the floor its part is on (the site
// past the last floor), and how to put an asset on it.
struct Case {
    std::string name;
    Project project;
    Id id;
    std::string kind;
    std::string role;
    std::size_t floor = 0;
    std::size_t placementFloor = 0;
    std::string asset;
};

// Every 0.4.0 part kind that takes a whole asset, each in a project it builds in.
std::vector<Case> cases()
{
    std::vector<Case> out;
    {
        Case c{"column", squareWithRoom(), "cl1", "column", "column", 0, 0, "column_kit"};
        Column column;
        column.id = "cl1";
        column.x = 2.0;
        column.y = 2.0;
        column.height = 2.6;
        c.project.plan.floors[0].columns.push_back(column);
        out.push_back(std::move(c));
    }
    {
        Case c{"awning", squareWithRoom(), "aw1", "awning", "awning", 0, 0, "awning_kit"};
        Awning awning;
        awning.id = "aw1";
        awning.wall = "w1";
        awning.side = WallSide::Left;
        c.project.plan.floors[0].awnings.push_back(awning);
        out.push_back(std::move(c));
    }
    {
        Case c{"pergola", squareWithRoom(), "pg1", "pergola", "pergola", 0, 0, "pergola_kit"};
        Pergola pergola;
        pergola.id = "pg1";
        pergola.outline = {{6.0, 0.0}, {10.0, 0.0}, {10.0, 3.0}, {6.0, 3.0}};
        c.project.plan.floors[0].pergolas.push_back(pergola);
        out.push_back(std::move(c));
    }
    {
        Case c{"band", squareWithRoom(), "bd1", "band", "band", 0, 0, "band_kit"};
        FacadeBand band;
        band.id = "bd1";
        band.height = 1.0;
        band.profileHeight = 0.2;
        band.profileDepth = 0.1;
        c.project.plan.floors[0].bands.push_back(band);
        out.push_back(std::move(c));
    }
    {
        Case c{"surround", squareWithRoom(), "o1", "surround", "surround", 0, 0, "surround_kit"};
        Opening window;
        window.id = "o1";
        window.wall = "w1";
        window.offset = 2.0;
        window.type = OpeningType::Window;
        window.width = 1.2;
        window.height = 1.2;
        window.sill = 0.8;
        window.autoFrame = false;
        window.surround = OpeningSurround{};
        c.project.plan.floors[0].openings.push_back(window);
        out.push_back(std::move(c));
    }
    {
        Case c{"frame", squareWithRoom(), "fr1", "frame", "frame", 1, 0, "frame_kit"};
        FacadeFrame frame;
        frame.id = "fr1";
        frame.wall = "w1";
        frame.start = 1.0;
        frame.end = 3.0;
        frame.fromFloor = "f1";
        frame.toFloor = "f1";
        c.project.plan.frames.push_back(frame);
        out.push_back(std::move(c));
    }
    {
        Case c{"light well grating", makeNewProject(), "lw1", "light_well", "grating", 0, 0, "grating_kit"};
        c.project.plan.floors = {boxFloor("b1", "b", 6.0, 2.6), boxFloor("f1", "g", 6.0, 3.0)};
        c.project.plan.groundFloor = "f1";
        LightWell well;
        well.id = "lw1";
        well.outline = {{1.0, -2.25}, {3.0, -2.25}, {3.0, -0.25}, {1.0, -0.25}};
        well.wallThickness = 0.1;
        well.grating = true;
        c.project.plan.floors[0].lightWells.push_back(well);
        out.push_back(std::move(c));
    }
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

TEST_CASE("each 0.4.0 part takes its asset in place of Plynth's part", "[core][partasset][build]")
{
    for (Case c : cases()) {
        INFO(c.name);
        const BuildPlan bare = makeBuildPlan(c.project, kitLibrary());
        REQUIRE(partOf(bare, c.floor, c.id, c.kind) != nullptr);
        CHECK(placementsOf(bare, c.placementFloor, c.id, c.role).empty());

        fieldOf(c) = kit(c.asset);
        const BuildPlan swapped = makeBuildPlan(c.project, kitLibrary());
        CHECK_FALSE(anyAssetProblem(swapped));
        const std::vector<PartAssetPlacement> placed = placementsOf(swapped, c.placementFloor, c.id, c.role);
        REQUIRE_FALSE(placed.empty());
        CHECK(placed[0].kind == c.kind);
        CHECK(placed[0].build.asset == c.asset);
        CHECK(placed[0].object.find(c.id + "_" + partAssetRoleWord(c.role) + "_01") != std::string::npos);
        if (c.kind == "light_well") {
            const BuildPart* well = partOf(swapped, c.floor, c.id, c.kind);
            REQUIRE(well);
            CHECK(well->prisms.size() < partOf(bare, c.floor, c.id, c.kind)->prisms.size());
        } else {
            CHECK(partOf(swapped, c.floor, c.id, c.kind) == nullptr);
        }
        CHECK(std::any_of(swapped.assets.begin(), swapped.assets.end(), [&](const BuildAsset& a) { return a.id == c.asset; }));

        test::TempDir tmp("partasset-kind");
        const Json job = makeBuildJob(c.project, swapped, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
        CHECK(job["params"]["floors"][c.placementFloor].contains("part_assets"));
        const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
        INFO(problem);
        CHECK(problem.empty());
    }
}

TEST_CASE("each 0.4.0 part falls back to Plynth's part when its asset is missing", "[core][partasset][build]")
{
    for (Case c : cases()) {
        INFO(c.name);
        const BuildPlan bare = makeBuildPlan(c.project, kitLibrary());
        fieldOf(c) = kit("gone");
        const BuildPlan fallen = makeBuildPlan(c.project, kitLibrary());
        CHECK(planHas(fallen, "missing_asset", c.id));
        CHECK(placementsOf(fallen, c.placementFloor, c.id, c.role).empty());
        const BuildPart* own = partOf(fallen, c.floor, c.id, c.kind);
        const BuildPart* plain = partOf(bare, c.floor, c.id, c.kind);
        REQUIRE(own);
        REQUIRE(plain);
        CHECK(*own == *plain);
    }
}

TEST_CASE("each 0.4.0 part with an asset builds as before without a library", "[core][partasset][build]")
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

TEST_CASE("pergola posts take their own asset and the beams stay Plynth's", "[core][partasset][build]")
{
    Case c = cases()[2];
    REQUIRE(c.kind == "pergola");
    const BuildPlan bare = makeBuildPlan(c.project, kitLibrary());
    c.project.plan.floors[0].pergolas[0].postAsset = kit("post_kit");
    const BuildPlan swapped = makeBuildPlan(c.project, kitLibrary());
    const std::vector<PartAssetPlacement> posts = placementsOf(swapped, 0, "pg1", "post");
    REQUIRE(posts.size() >= 4);
    CHECK(posts[0].object == "f1_pg1_Post_01");
    const BuildPart* part = partOf(swapped, 0, "pg1", "pergola");
    REQUIRE(part);
    REQUIRE(partOf(bare, 0, "pg1", "pergola"));
    CHECK(part->prisms.size() < partOf(bare, 0, "pg1", "pergola")->prisms.size());

    c.project.plan.floors[0].pergolas[0].postAsset = kit("gone");
    const BuildPlan fallen = makeBuildPlan(c.project, kitLibrary());
    CHECK(planHas(fallen, "missing_asset", "pg1"));
    REQUIRE(partOf(fallen, 0, "pg1", "pergola"));
    CHECK(*partOf(fallen, 0, "pg1", "pergola") == *partOf(bare, 0, "pg1", "pergola"));
}

TEST_CASE("a pergola that is not a rectangle cannot take a whole asset", "[core][partasset][build]")
{
    Case c = cases()[2];
    c.project.plan.floors[0].pergolas[0].outline = {{6.0, 0.0}, {10.0, 0.0}, {8.0, 3.0}};
    c.project.plan.floors[0].pergolas[0].asset = kit("pergola_kit");
    const BuildPlan plan = makeBuildPlan(c.project, kitLibrary());
    CHECK(planHas(plan, "part_asset_cannot_fit", "pg1"));
    CHECK(partOf(plan, 0, "pg1", "pergola") != nullptr);
}

TEST_CASE("a band asset is repeated along every straight piece of the band", "[core][partasset][build]")
{
    Case c = cases()[3];
    REQUIRE(c.kind == "band");
    c.project.plan.floors[0].bands[0].asset = kit("band_kit");
    const BuildPlan plan = makeBuildPlan(c.project, kitLibrary());
    const std::vector<PartAssetPlacement> copies = placementsOf(plan, 0, "bd1", "band");
    CHECK(copies.size() >= 16);
    for (const PartAssetPlacement& p : copies) {
        CHECK(p.build.scale.y == Approx(1.0).margin(0.2));
        CHECK(p.build.scale.z == Approx(1.0).margin(0.01));
        CHECK(p.build.location.z == Approx(1.0).margin(1e-6));
    }
}

TEST_CASE("an explicit frame replaces each 0.4.0 large fill and the fill is the fallback", "[core][partasset][fill]")
{
    struct Fill {
        const char* fill;
        OpeningType type;
        double width;
        double height;
        const char* asset;
    };
    for (const Fill& f : {Fill{"garage_door", OpeningType::Door, 0.9, 2.1, "door_kit"},
                          Fill{"roller_shutter", OpeningType::Door, 0.9, 2.1, "door_kit"},
                          Fill{"bifold_door", OpeningType::Door, 0.9, 2.1, "door_kit"},
                          Fill{"shop_front", OpeningType::Window, 2.4, 2.4, "shop_kit"}}) {
        INFO(f.fill);
        Project p = squareWithRoom();
        Opening o;
        o.id = "o1";
        o.wall = "w1";
        o.offset = 2.0;
        o.type = f.type;
        o.width = f.width;
        o.height = f.height;
        o.fill = f.fill;
        o.frame = f.asset;
        p.plan.floors[0].openings.push_back(o);
        const BuildPlan plan = makeBuildPlan(p, kitLibrary());
        REQUIRE(plan.finish.size() == 1);
        const auto& placed = plan.finish[0].openingAssets;
        REQUIRE(placed.size() == 1);
        CHECK(placed[0].opening == "o1");
        CHECK(placed[0].build.asset == f.asset);
        CHECK(plan.floors[0].openings[0].fill == std::optional<std::string>(f.fill));

        p.plan.floors[0].openings[0].frame = "gone";
        const BuildPlan fallen = makeBuildPlan(p, kitLibrary());
        CHECK(fallen.finish[0].openingAssets.empty());
        CHECK(planHas(fallen, "missing_asset", "o1"));
        CHECK(fallen.floors[0].openings[0].fill == std::optional<std::string>(f.fill));
    }
}

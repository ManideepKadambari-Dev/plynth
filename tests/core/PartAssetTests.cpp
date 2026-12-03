#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/Columns.h>
#include <plynth/core/CommandStack.h>
#include <plynth/core/PartAssets.h>
#include <plynth/core/PartSlots.h>
#include <plynth/core/commands/PartAssetCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// A library with a measured asset of each size the tests use, a broken one and an unmeasured one.
PartAssetLookup library()
{
    return [](std::string_view id) -> std::optional<PartAssetState> {
        if (id == "block") return PartAssetState{false, "", ItemSize{1.0, 0.5, 2.0}};
        if (id == "pillar") return PartAssetState{false, "", ItemSize{0.4, 0.3, 2.4}};
        if (id == "rail") return PartAssetState{false, "", ItemSize{1.0, 0.2, 0.3}};
        if (id == "pane") return PartAssetState{false, "", ItemSize{1.0, 0.05, 2.0}};
        if (id == "heap") return PartAssetState{false, "", ItemSize{1.0, 2.0, 0.5}};
        if (id == "cracked") return PartAssetState{true, "asset.blend is missing.", ItemSize{1.0, 1.0, 1.0}};
        if (id == "raw") return PartAssetState{false, "", std::nullopt};
        return std::nullopt;
    };
}

// A part asset naming a catalog id, its size left for the library to give.
PartAsset assetNamed(const std::string& id)
{
    PartAsset a;
    a.id = id;
    a.size = {1.0, 1.0, 1.0};
    return a;
}

// A box at the origin, not turned.
PartAssetTarget boxOf(double width, double depth, double height)
{
    PartAssetTarget t;
    t.width = width;
    t.depth = depth;
    t.height = height;
    return t;
}

// Whether a list holds a problem with this code.
bool has(const std::vector<BuildProblem>& problems, const std::string& code)
{
    return std::any_of(problems.begin(), problems.end(), [&](const BuildProblem& p) { return p.code == code; });
}

// Whether the build plan lists a problem with this code about an object.
bool planHas(const BuildPlan& plan, const std::string& code, const Id& object)
{
    return std::any_of(plan.problems.begin(), plan.problems.end(),
                       [&](const BuildProblem& p) { return p.code == code && p.object == object; });
}

// The square project with a column cl1 in the middle.
Project squareWithColumn()
{
    Project p = test::squareProjectWithWalls();
    Column c;
    c.id = "cl1";
    c.x = 2.0;
    c.y = 2.0;
    p.plan.floors[0].columns.push_back(c);
    return p;
}

// The input of a part maker for the square's first floor with the test library.
struct MakerInput {
    Project project = test::squareProjectWithWalls();
    PartInput input;

    MakerInput()
    {
        input.project = &project;
        input.floor = &project.plan.floors[0];
        input.asset = library();
    }
};

// A build asset source over the test library.
BuildAssetSource buildLibrary()
{
    return [](std::string_view id) -> std::optional<BuildAssetState> {
        const std::filesystem::path path = "C:/library/items/x/asset.blend";
        if (id == "cracked") return BuildAssetState{path, true, "asset.blend is missing.", {}, std::nullopt};
        if (id == "raw") return BuildAssetState{path, false, "", {}, std::nullopt};
        if (id == "tall_pillar") return BuildAssetState{path, false, "", {}, ItemSize{0.3, 0.3, 2.9}};
        if (id == "tiny") return BuildAssetState{path, false, "", {}, ItemSize{0.05, 0.05, 0.4}};
        return std::nullopt;
    };
}

// The part of the first floor with an id and a kind. Null when there is none.
const BuildPart* partOf(const BuildPlan& plan, const Id& id, const std::string& kind)
{
    for (const BuildPart& part : plan.floorParts.at(0)) {
        if (part.id == id && part.kind == kind) return &part;
    }
    return nullptr;
}

}

TEST_CASE("the box fit stretches each axis to the box", "[core][partasset]")
{
    MakerInput m;
    PartAssetTarget box = boxOf(1.1, 0.5, 2.0);
    box.base = {1.0, -2.0, 3.0};
    box.rotationZ = 0.5;
    const PartAssetFitResult r = fitPartAsset(m.input, "aw1", "awning", "awning", assetNamed("block"), PartAssetFit::Box, {box});
    REQUIRE_FALSE(r.usePlynthPart);
    REQUIRE(r.placements.size() == 1);
    const PartAssetPlacement& p = r.placements[0];
    CHECK(p.part == "aw1");
    CHECK(p.kind == "awning");
    CHECK(p.role == "awning");
    CHECK(p.object == "f1_aw1_Awning_01");
    CHECK(p.build.asset == "block");
    CHECK(p.build.location == Vec3{1.0, -2.0, 3.0});
    CHECK(p.build.rotationZ == 0.5);
    CHECK(p.build.scale.x == Approx(1.1));
    CHECK(p.build.scale.y == Approx(1.0));
    CHECK(p.build.scale.z == Approx(1.0));
    CHECK(r.problems.empty());
}

TEST_CASE("the post fit scales the plan sides alike and stretches the height", "[core][partasset]")
{
    MakerInput m;
    const PartAssetFitResult r = fitPartAsset(m.input, "cl1", "column", "column", assetNamed("pillar"), PartAssetFit::Post,
                                              {boxOf(0.5, 0.5, 3.0)});
    REQUIRE(r.placements.size() == 1);
    CHECK(r.placements[0].build.scale.x == Approx(1.25));
    CHECK(r.placements[0].build.scale.y == Approx(1.25));
    CHECK(r.placements[0].build.scale.z == Approx(1.25));
    CHECK(has(r.problems, "part_asset_stretched"));
}

TEST_CASE("the run fit lays copies side by side along the box", "[core][partasset]")
{
    MakerInput m;
    PartAssetTarget box = boxOf(3.4, 0.2, 0.3);
    box.base = {10.0, 5.0, 1.0};
    box.rotationZ = std::numbers::pi / 2.0;
    const PartAssetFitResult r = fitPartAsset(m.input, "bd1", "band", "band", assetNamed("rail"), PartAssetFit::Run, {box});
    REQUIRE(r.placements.size() == 3);
    const double piece = 3.4 / 3.0;
    for (std::size_t i = 0; i < 3; ++i) {
        const PartAssetPlacement& p = r.placements[i];
        const double along = -1.7 + piece * (static_cast<double>(i) + 0.5);
        CHECK(p.build.location.x == Approx(10.0).margin(1e-9));
        CHECK(p.build.location.y == Approx(5.0 + along));
        CHECK(p.build.location.z == Approx(1.0));
        CHECK(p.build.scale.x == Approx(piece));
        CHECK(p.build.scale.y == Approx(1.0));
        CHECK(p.build.scale.z == Approx(1.0));
    }
    CHECK(r.placements[0].object == "f1_bd1_Band_01");
    CHECK(r.placements[2].object == "f1_bd1_Band_03");
    CHECK(has(r.problems, "part_asset_stretched"));
}

TEST_CASE("the run fit numbers copies across every box", "[core][partasset]")
{
    MakerInput m;
    const PartAssetFitResult r = fitPartAsset(m.input, "bd1", "band", "band", assetNamed("rail"), PartAssetFit::Run,
                                              {boxOf(2.0, 0.2, 0.3), boxOf(1.0, 0.2, 0.3)});
    REQUIRE(r.placements.size() == 3);
    CHECK(r.placements[2].object == "f1_bd1_Band_03");
    CHECK(r.problems.empty());
}

TEST_CASE("the panel fit keeps the asset's depth", "[core][partasset]")
{
    MakerInput m;
    const PartAssetFitResult r = fitPartAsset(m.input, "w1", "curtain_wall", "panel", assetNamed("pane"), PartAssetFit::Panel,
                                              {boxOf(1.5, 0.3, 2.5)});
    REQUIRE(r.placements.size() == 1);
    CHECK(r.placements[0].build.scale.x == Approx(1.5));
    CHECK(r.placements[0].build.scale.y == Approx(1.0));
    CHECK(r.placements[0].build.scale.z == Approx(1.25));
    CHECK(r.placements[0].object == "f1_w1_Panel_01");
}

TEST_CASE("the scatter fit scales alike on every axis to the largest side", "[core][partasset]")
{
    MakerInput m;
    const PartAssetFitResult r = fitPartAsset(m.input, "ruin", "rubble", "rubble", assetNamed("heap"), PartAssetFit::Scatter,
                                              {boxOf(3.0, 1.0, 1.0)});
    REQUIRE(r.placements.size() == 1);
    CHECK(r.placements[0].build.scale == Vec3{1.5, 1.5, 1.5});
}

TEST_CASE("an asset that cannot fit leaves Plynth's part in place", "[core][partasset]")
{
    MakerInput m;
    const PartAssetFitResult tooBig = fitPartAsset(m.input, "aw1", "awning", "awning", assetNamed("block"), PartAssetFit::Box,
                                                {boxOf(3.0, 0.5, 2.0)});
    CHECK(tooBig.usePlynthPart);
    CHECK(tooBig.placements.empty());
    REQUIRE(has(tooBig.problems, "part_asset_cannot_fit"));
    CHECK(tooBig.problems[0].severity == BuildSeverity::Warning);
    CHECK(tooBig.problems[0].object == "aw1");
    CHECK(tooBig.problems[0].floor == "f1");

    const PartAssetFitResult small = fitPartAsset(m.input, "aw1", "awning", "awning", assetNamed("block"), PartAssetFit::Box,
                                                  {boxOf(0.4, 0.5, 2.0)});
    CHECK(small.usePlynthPart);
    CHECK(has(small.problems, "part_asset_cannot_fit"));
}

TEST_CASE("every box fits or none is used", "[core][partasset]")
{
    MakerInput m;
    const PartAssetFitResult r = fitPartAsset(m.input, "pg1", "pergola", "post", assetNamed("pillar"), PartAssetFit::Post,
                                              {boxOf(0.4, 0.4, 2.4), boxOf(0.4, 0.4, 9.0)});
    CHECK(r.usePlynthPart);
    CHECK(r.placements.empty());
    CHECK(has(r.problems, "part_asset_cannot_fit"));
}

TEST_CASE("a stretch within ten percent gives no warning", "[core][partasset]")
{
    MakerInput m;
    const PartAssetFitResult r = fitPartAsset(m.input, "aw1", "awning", "awning", assetNamed("block"), PartAssetFit::Box,
                                              {boxOf(1.1, 0.5, 2.0)});
    CHECK_FALSE(r.usePlynthPart);
    CHECK(r.problems.empty());
}

TEST_CASE("a missing, broken or unmeasured asset falls back with its problem", "[core][partasset]")
{
    MakerInput m;
    const auto fit = [&](const std::string& id) {
        return fitPartAsset(m.input, "cl1", "column", "column", assetNamed(id), PartAssetFit::Post, {boxOf(0.4, 0.4, 2.4)});
    };
    const PartAssetFitResult missing = fit("gone");
    CHECK(missing.usePlynthPart);
    REQUIRE(missing.problems.size() == 1);
    CHECK(missing.problems[0].code == "missing_asset");
    CHECK(missing.problems[0].severity == BuildSeverity::Error);
    CHECK(missing.problems[0].object == "cl1");
    CHECK(missing.problems[0].step == "check");

    const PartAssetFitResult broken = fit("cracked");
    CHECK(broken.usePlynthPart);
    REQUIRE(broken.problems.size() == 1);
    CHECK(broken.problems[0].code == "asset_broken");
    CHECK(broken.problems[0].message.find("asset.blend is missing.") != std::string::npos);

    const PartAssetFitResult raw = fit("raw");
    CHECK(raw.usePlynthPart);
    REQUIRE(raw.problems.size() == 1);
    CHECK(raw.problems[0].code == "asset_unmeasured");
    CHECK(raw.problems[0].severity == BuildSeverity::Warning);
}

TEST_CASE("no asset, no boxes or no library build Plynth's part with no problem", "[core][partasset]")
{
    MakerInput m;
    CHECK(fitPartAsset(m.input, "cl1", "column", "column", std::nullopt, PartAssetFit::Post, {boxOf(0.4, 0.4, 2.4)}).usePlynthPart);
    const PartAssetFitResult none = fitPartAsset(m.input, "cl1", "column", "column", assetNamed("pillar"), PartAssetFit::Post, {});
    CHECK(none.usePlynthPart);
    CHECK(none.problems.empty());
    m.input.asset = {};
    const PartAssetFitResult noLibrary =
        fitPartAsset(m.input, "cl1", "column", "column", assetNamed("pillar"), PartAssetFit::Post, {boxOf(0.4, 0.4, 2.4)});
    CHECK(noLibrary.usePlynthPart);
    CHECK(noLibrary.problems.empty());
}

TEST_CASE("a placement carries the asset's look", "[core][partasset]")
{
    MakerInput m;
    PartAsset a = assetNamed("pillar");
    a.materials = {{"Metal", "steel"}};
    a.hiddenParts = {"lid"};
    const PartAssetFitResult r = fitPartAsset(m.input, "cl1", "column", "column", a, PartAssetFit::Post, {boxOf(0.4, 0.4, 2.4)});
    REQUIRE(r.placements.size() == 1);
    REQUIRE(r.placements[0].materials.size() == 1);
    CHECK(r.placements[0].materials[0].slot == "Metal");
    CHECK(r.placements[0].materials[0].material == "steel");
    CHECK(r.placements[0].hiddenParts == std::vector<std::string>{"lid"});
}

TEST_CASE("role words and the site prefix name the copies", "[core][partasset]")
{
    CHECK(partAssetRoleWord("lift_door") == "LiftDoor");
    CHECK(partAssetRoleWord("corner_post") == "CornerPost");
    CHECK(partAssetRoleWord("post") == "Post");
    MakerInput m;
    m.input.floor = nullptr;
    const PartAssetFitResult r = fitPartAsset(m.input, "x1", "column", "lift_door", assetNamed("block"), PartAssetFit::Box,
                                              {boxOf(1.0, 0.5, 2.0)});
    REQUIRE(r.placements.size() == 1);
    CHECK(r.placements[0].object == "Site_x1_LiftDoor_01");
}

TEST_CASE("partAssetFor takes the measured size of a catalog asset", "[core][partasset]")
{
    AssetInfo info;
    info.id = "pillar";
    info.size = {0.4, 0.3, 2.4};
    const std::optional<PartAsset> a = partAssetFor(info);
    REQUIRE(a);
    CHECK(a->id == "pillar");
    CHECK(a->size == ItemSize{0.4, 0.3, 2.4});
    CHECK(a->materials.empty());
    info.size = {};
    CHECK_FALSE(partAssetFor(info));
}

TEST_CASE("the 0.4.0 part kinds are registered hosts", "[core][partasset]")
{
    std::vector<std::string> ids;
    for (const PartAssetHost* host : allPartAssetHosts()) ids.emplace_back(host->id());
    CHECK(std::is_sorted(ids.begin(), ids.end()));
    for (const char* id : {"awning", "band", "column", "frame", "light_well", "pergola", "surround"}) {
        INFO(id);
        CHECK(std::find(ids.begin(), ids.end(), id) != ids.end());
    }
}

TEST_CASE("a host with a taken or bad id is refused", "[core][partasset]")
{
    class Named final : public PartAssetHost {
    public:
        explicit Named(std::string id) : id_(std::move(id)) {}
        std::string_view id() const override { return id_; }
        std::vector<PartAssetRole> roles() const override { return {}; }
        std::optional<PartAsset>* assetField(Plan&, std::string_view, std::string_view) const override { return nullptr; }

    private:
        std::string id_;
    };
    CHECK_FALSE(registerPartAssetHost(std::make_unique<Named>("column")));
    CHECK_FALSE(registerPartAssetHost(std::make_unique<Named>("Bad Id")));
    CHECK_FALSE(registerPartAssetHost(nullptr));
}

TEST_CASE("the registry finds the field of each role of a part", "[core][partasset]")
{
    Project p = squareWithColumn();
    Floor& floor = p.plan.floors[0];
    Pergola pergola;
    pergola.id = "pg1";
    floor.pergolas.push_back(pergola);
    Opening plain = test::doorOn("w1", 2.0);
    plain.id = "o1";
    floor.openings.push_back(plain);
    LightWell well;
    well.id = "lw1";
    floor.lightWells.push_back(well);

    const PartAssetHost* column = partAssetHostFor(p.plan, "cl1");
    REQUIRE(column);
    CHECK(column->id() == "column");
    CHECK(partAssetField(p.plan, "cl1", "column") == &floor.columns[0].asset);
    CHECK(partAssetField(p.plan, "cl1", "post") == nullptr);
    CHECK(partAssetField(p.plan, "nope", "column") == nullptr);
    CHECK(partAssetHostFor(p.plan, "nope") == nullptr);

    const std::vector<PartAssetRoleOf> pergolaRoles = partAssetRolesFor(p.plan, "pg1");
    REQUIRE(pergolaRoles.size() == 2);
    CHECK(pergolaRoles[0].role.role == "pergola");
    CHECK(pergolaRoles[0].role.fit == PartAssetFit::Box);
    CHECK(pergolaRoles[1].role.role == "post");
    CHECK(pergolaRoles[1].role.fit == PartAssetFit::Post);
    CHECK(partAssetField(p.plan, "pg1", "post") == &floor.pergolas[0].postAsset);

    CHECK(partAssetRolesFor(p.plan, "o1").empty());
    floor.openings[0].surround = OpeningSurround{};
    REQUIRE(partAssetRolesFor(p.plan, "o1").size() == 1);
    CHECK(partAssetField(p.plan, "o1", "surround") == &floor.openings[0].surround->asset);

    CHECK(partAssetRolesFor(p.plan, "lw1").empty());
    floor.lightWells[0].grating = true;
    CHECK(partAssetField(p.plan, "lw1", "grating") == &floor.lightWells[0].gratingAsset);
    const std::optional<PartAssetRole> role = findPartAssetRole(*partAssetHostFor(p.plan, "lw1"), "grating");
    REQUIRE(role);
    CHECK(role->label == "Grating");
}

TEST_CASE("setting a part asset swaps, keeps or clears the look and undoes", "[core][partasset][commands]")
{
    Project p = squareWithColumn();
    const Project before = p;
    CommandStack stack;
    PartAsset pillar = assetNamed("pillar");
    pillar.size = {0.4, 0.3, 2.4};
    test::requireOk(stack.push(std::make_unique<SetPartAssetCommand>("cl1", "column", pillar), p));
    REQUIRE(p.plan.floors[0].columns[0].asset);
    CHECK(p.plan.floors[0].columns[0].asset->size == ItemSize{0.4, 0.3, 2.4});
    test::requireOk(checkPlan(p.plan));

    test::requireOk(stack.push(std::make_unique<SetPartAssetLookCommand>(
                                   "cl1", "column", std::vector<ItemMaterial>{{"Wood", "oak"}, {"Metal", "steel"}},
                                   std::vector<std::string>{"lid", "base", "lid"}),
                               p));
    const PartAsset& looked = *p.plan.floors[0].columns[0].asset;
    REQUIRE(looked.materials.size() == 2);
    CHECK(looked.materials[0].slot == "Metal");
    CHECK(looked.hiddenParts == std::vector<std::string>{"base", "lid"});
    test::requireOk(checkPlan(p.plan));

    test::requireOk(stack.push(std::make_unique<SetPartAssetCommand>("cl1", "column", pillar), p));
    CHECK(p.plan.floors[0].columns[0].asset->materials.size() == 2);

    test::requireOk(stack.push(std::make_unique<SetPartAssetCommand>("cl1", "column", assetNamed("block")), p));
    CHECK(p.plan.floors[0].columns[0].asset->id == "block");
    CHECK(p.plan.floors[0].columns[0].asset->materials.empty());
    CHECK(p.plan.floors[0].columns[0].asset->hiddenParts.empty());

    test::requireOk(stack.push(std::make_unique<SetPartAssetCommand>("cl1", "column", std::nullopt), p));
    CHECK_FALSE(p.plan.floors[0].columns[0].asset);

    stack.undo(p);
    CHECK(p.plan.floors[0].columns[0].asset->id == "block");
    stack.undo(p);
    stack.undo(p);
    CHECK(p.plan.floors[0].columns[0].asset->materials.size() == 2);
    stack.undo(p);
    stack.undo(p);
    CHECK(p == before);
}

TEST_CASE("the part asset commands refuse an unknown part, role or a look without an asset", "[core][partasset][commands]")
{
    Project p = squareWithColumn();
    const Project before = p;
    SetPartAssetCommand unknownPart("nope", "column", assetNamed("pillar"));
    CHECK(unknownPart.apply(p).code == ErrorCode::NotFound);
    SetPartAssetCommand unknownRole("cl1", "post", assetNamed("pillar"));
    const Status role = unknownRole.apply(p);
    CHECK(role.code == ErrorCode::NotFound);
    CHECK(role.message.find("column") != std::string::npos);
    PartAsset bad = assetNamed("pillar");
    bad.size.width = 0.0;
    CHECK(SetPartAssetCommand("cl1", "column", bad).apply(p).code == ErrorCode::InvalidValue);
    SetPartAssetLookCommand look("cl1", "column", {{"Metal", "steel"}}, {});
    CHECK(look.apply(p).code == ErrorCode::InvalidValue);
    SetPartAssetLookCommand badLook("cl1", "column", {{"Metal", "not a name"}}, {});
    p.plan.floors[0].columns[0].asset = assetNamed("pillar");
    CHECK(badLook.apply(p).code == ErrorCode::InvalidValue);
    p.plan.floors[0].columns[0].asset.reset();
    CHECK(p == before);
}

TEST_CASE("look changes with the same key merge into one undo step", "[core][partasset][commands]")
{
    Project p = squareWithColumn();
    p.plan.floors[0].columns[0].asset = assetNamed("pillar");
    const Project before = p;
    CommandStack stack;
    bool merged = false;
    test::requireOk(stack.push(std::make_unique<SetPartAssetLookCommand>("cl1", "column", std::vector<ItemMaterial>{{"Metal", "steel"}},
                                                                         std::vector<std::string>{}, 7),
                               p, &merged));
    CHECK_FALSE(merged);
    test::requireOk(stack.push(std::make_unique<SetPartAssetLookCommand>("cl1", "column", std::vector<ItemMaterial>{{"Metal", "brass"}},
                                                                         std::vector<std::string>{}, 7),
                               p, &merged));
    CHECK(merged);
    CHECK(p.plan.floors[0].columns[0].asset->materials[0].material == "brass");
    stack.undo(p);
    CHECK(p == before);
}

TEST_CASE("a column asset replaces the column in the build and its job", "[core][partasset][build]")
{
    Project p = squareWithColumn();
    const double height = columnHeight(p.plan.floors[0], p.plan.floors[0].columns[0]);
    PartAsset tall = assetNamed("tall_pillar");
    tall.size = {0.3, 0.3, 2.9};
    tall.materials = {{"Metal", "steel"}};
    p.plan.floors[0].columns[0].asset = tall;
    const BuildPlan plan = makeBuildPlan(p, buildLibrary());
    CHECK(partOf(plan, "cl1", "column") == nullptr);
    REQUIRE(plan.partAssets.size() == 1);
    REQUIRE(plan.partAssets[0].size() == 1);
    const PartAssetPlacement& placed = plan.partAssets[0][0];
    CHECK(placed.object == "f1_cl1_Column_01");
    CHECK(placed.build.location.x == Approx(2.0));
    CHECK(placed.build.location.y == Approx(-2.0));
    CHECK(placed.build.scale.x == Approx(1.0));
    CHECK(placed.build.scale.z == Approx(height / 2.9));
    CHECK(std::any_of(plan.assets.begin(), plan.assets.end(), [](const BuildAsset& a) { return a.id == "tall_pillar"; }));

    test::TempDir tmp("partasset-job");
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    const Json& list = job["params"]["floors"][0]["part_assets"];
    REQUIRE(list.size() == 1);
    CHECK(list[0]["kind"] == "column");
    CHECK(list[0]["materials"][0]["slot"] == "Metal");
    CHECK(list[0]["materials"][0]["build_slot"].is_string());
    const std::string problem = test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
    const std::string listProblem = test::schemaProblem("blender-job-part-assets.schema.json", nlohmann::json::parse(list.dump()));
    INFO(listProblem);
    CHECK(listProblem.empty());
}

TEST_CASE("a column whose asset is missing, broken, unmeasured or does not fit is built by Plynth", "[core][partasset][build]")
{
    for (const char* id : {"gone", "cracked", "raw", "tiny"}) {
        INFO(id);
        Project p = squareWithColumn();
        p.plan.floors[0].columns[0].asset = assetNamed(id);
        const BuildPlan plan = makeBuildPlan(p, buildLibrary());
        CHECK(partOf(plan, "cl1", "column") != nullptr);
        CHECK(plan.partAssets.at(0).empty());
        const std::string code = std::string(id) == "gone"      ? "missing_asset"
                                 : std::string(id) == "cracked" ? "asset_broken"
                                 : std::string(id) == "raw"     ? "asset_unmeasured"
                                                                : "part_asset_cannot_fit";
        CHECK(planHas(plan, code, "cl1"));
    }
}

TEST_CASE("a plan without part assets builds the same with or without a library", "[core][partasset][build]")
{
    const Project p = squareWithColumn();
    const BuildPlan bare = makeBuildPlan(p, {});
    const BuildPlan withLibrary = makeBuildPlan(p, buildLibrary());
    CHECK(bare.floorParts == withLibrary.floorParts);
    CHECK(withLibrary.partAssets.at(0).empty());
    CHECK(partOf(withLibrary, "cl1", "column") != nullptr);
}

TEST_CASE("a copy of a part asset keeps its own slots in the export", "[core][partasset]")
{
    Project p = squareWithColumn();
    p.plan.floors[0].columns[0].asset = assetNamed("pillar");
    Column other;
    other.id = "cl2";
    p.plan.floors[0].columns.push_back(other);
    BuiltMaterial paint;
    paint.name = "Paint";
    paint.material = "paint";
    const std::vector<BuiltObjectSlots> objects = {{"f1_cl1_Column_01", {"Paint"}}, {"f1_cl2_Column", {"Paint"}}};
    const std::vector<PartSlot> slots = partSlots(p.plan, {paint}, objects);
    CHECK(std::none_of(slots.begin(), slots.end(), [](const PartSlot& s) { return s.object == "f1_cl1_Column_01"; }));
    CHECK(std::any_of(slots.begin(), slots.end(), [](const PartSlot& s) { return s.object == "f1_cl2_Column"; }));
}

#include "BuildFixtures.h"
#include "SchemaSupport.h"
#include "SquareFixtures.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/RailingAssets.h>
#include <plynth/core/Railings.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <memory>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// A style with one piece of every role, one box each, posts at the run's post places.
class EveryRoleStyle final : public RailingStyle {
public:
    std::string_view id() const override { return "test_every_role"; }
    std::string_view name() const override { return "Every role"; }
    int sortKey() const override { return 901; }
    std::vector<RailingPiece> run(const RailingRunInput& input) const override
    {
        const auto box = [](double u0, double u1, double z0, double z1) {
            PartPrism prism;
            prism.outline = {{u0, -0.03}, {u1, -0.03}, {u1, 0.03}, {u0, 0.03}};
            prism.bottom = z0;
            prism.top = z1;
            return prism;
        };
        std::vector<RailingPiece> out;
        RailingPiece posts;
        posts.role = RailingPiece::Role::Post;
        for (const double u : {0.0, input.length / 2.0, input.length}) {
            if ((u == 0.0 && !input.postAtStart) || (u == input.length && !input.postAtEnd)) continue;
            posts.prisms.push_back(box(u - 0.03, u + 0.03, 0.0, input.height));
        }
        out.push_back(posts);
        RailingPiece rail;
        rail.role = RailingPiece::Role::Rail;
        rail.prisms.push_back(box(0.0, input.length, input.height - 0.05, input.height));
        out.push_back(rail);
        RailingPiece shoe;
        shoe.role = RailingPiece::Role::Shoe;
        shoe.prisms.push_back(box(0.0, input.length, 0.0, 0.05));
        out.push_back(shoe);
        RailingPiece infill;
        infill.role = RailingPiece::Role::Infill;
        infill.prisms.push_back(box(0.2, input.length - 0.2, 0.1, 0.6));
        out.push_back(infill);
        RailingPiece glass;
        glass.role = RailingPiece::Role::Glass;
        glass.prisms.push_back(box(0.2, input.length - 0.2, 0.6, 0.9));
        out.push_back(glass);
        return out;
    }
};

// Registers the test style once.
void registerStyle()
{
    static const bool once = registerRailingStyle(std::make_unique<EveryRoleStyle>());
    (void)once;
}

// A railing along plan points.
Railing railingOf(std::vector<PlanXY> points, bool closed = false)
{
    Railing r;
    r.id = "rl1";
    r.points = std::move(points);
    r.closed = closed;
    r.height = 1.0;
    return r;
}

// The build fixtures' project with one railing on its first floor.
Project projectWith(Railing railing)
{
    Project p = test::buildProject();
    p.plan.floors[0].railings = {std::move(railing)};
    return p;
}

// The placements of the one railing of a project.
std::vector<RailingAssetPlacement> placementsOf(const Project& p, const std::optional<ItemSize>& post,
                                                const std::optional<ItemSize>& panel)
{
    const std::vector<double> levels = floorElevations(p.plan);
    return railingAssetPlacements(p.plan, p.plan.floors[0], p.plan.floors[0].railings[0], levels, post, panel);
}

// A library with a post, a panel, a broken asset and one with no size.
BuildAssetSource library()
{
    return [](std::string_view id) -> std::optional<BuildAssetState> {
        const std::string path = "D:/Library/assets/items/" + std::string(id) + "/asset.blend";
        if (id == "baluster") return BuildAssetState{path, false, "", {}, ItemSize{0.05, 0.05, 0.9}};
        if (id == "panel") return BuildAssetState{path, false, "", {}, ItemSize{0.75, 0.03, 0.8}};
        if (id == "rusty") return BuildAssetState{path, true, "asset.blend is missing.", {}, std::nullopt};
        if (id == "fresh") return BuildAssetState{path, false, "", {}, std::nullopt};
        return std::nullopt;
    };
}

// The same as the lookup a part maker is given.
PartAssetLookup lookupOf(const BuildAssetSource& source)
{
    return [source](std::string_view id) -> std::optional<PartAssetState> {
        const auto state = source(id);
        if (!state) return std::nullopt;
        return PartAssetState{state->broken, state->problem, state->size};
    };
}

// What the railing maker gives for the first floor of a project.
PartOutput makerOutput(const Project& p, const PartAssetLookup& lookup)
{
    for (const PartMaker* maker : allPartMakers()) {
        if (maker->id() != "railings") continue;
        const std::vector<double> levels = floorElevations(p.plan);
        const std::vector<FloorBuild> floors;
        PartInput input;
        input.project = &p;
        input.floor = &p.plan.floors[0];
        input.levels = &levels;
        input.floors = &floors;
        input.asset = lookup;
        return maker->floorParts(input);
    }
    FAIL("no railing maker");
    return {};
}

// The prisms of the one railing part.
std::size_t prismCount(const PartOutput& out)
{
    REQUIRE(out.parts.size() == 1);
    return out.parts[0].prisms.size();
}

const ItemSize kPost{0.05, 0.05, 0.9};
const ItemSize kPanel{0.75, 0.03, 0.8};

}

TEST_CASE("Posts stand at every post place of an open line, stretched to the height", "[railing][assets]")
{
    Railing r = railingOf({{1.0, 1.0}, {4.0, 1.0}});
    r.postAsset = "baluster";
    const Project p = projectWith(r);
    const auto placements = placementsOf(p, kPost, std::nullopt);
    REQUIRE(placements.size() == 3);
    const double xs[] = {1.0, 2.5, 4.0};
    for (std::size_t i = 0; i < 3; ++i) {
        CHECK(placements[i].role == RailingAssetRole::Post);
        CHECK(placements[i].railing == "rl1");
        CHECK(placements[i].object == "f1_rl1_Post_0" + std::to_string(i + 1));
        CHECK(placements[i].build.asset == "baluster");
        CHECK(placements[i].build.location.x == Approx(xs[i]));
        CHECK(placements[i].build.location.y == Approx(-1.0));
        CHECK(placements[i].build.location.z == Approx(0.0));
        CHECK(placements[i].build.rotationZ == Approx(0.0));
        CHECK(placements[i].build.scale.x == Approx(1.0));
        CHECK(placements[i].build.scale.y == Approx(1.0));
        CHECK(placements[i].build.scale.z == Approx(1.0 / 0.9));
    }
}

TEST_CASE("The front of a post faces the right side of its run", "[railing][assets]")
{
    Railing r = railingOf({{1.0, 3.0}, {1.0, 1.0}});
    r.postAsset = "baluster";
    r.base = 0.4;
    const Project p = projectWith(r);
    const auto placements = placementsOf(p, kPost, std::nullopt);
    REQUIRE(placements.size() == 3);
    // The asset's front (-Y) turned by the angle must point to the run's right side.
    const double turn = placements[0].build.rotationZ;
    const double dirX = placements[2].build.location.x - placements[0].build.location.x;
    const double dirY = placements[2].build.location.y - placements[0].build.location.y;
    const double length = std::hypot(dirX, dirY);
    const double rightX = dirY / length;
    const double rightY = -dirX / length;
    CHECK(std::sin(turn) == Approx(rightX).margin(1e-9));
    CHECK(-std::cos(turn) == Approx(rightY).margin(1e-9));
    CHECK(placements[0].build.location.z == Approx(0.4));
}

TEST_CASE("Panels fill each gap between posts, stretched to fit", "[railing][assets]")
{
    Railing r = railingOf({{1.0, 1.0}, {4.0, 1.0}});
    r.panelAsset = "panel";
    const Project p = projectWith(r);
    const auto placements = placementsOf(p, std::nullopt, kPanel);
    // Two gaps of 1.5 m, each two panels of 0.75 m.
    REQUIRE(placements.size() == 4);
    const double xs[] = {1.375, 2.125, 2.875, 3.625};
    for (std::size_t i = 0; i < 4; ++i) {
        CHECK(placements[i].role == RailingAssetRole::Panel);
        CHECK(placements[i].object == "f1_rl1_Panel_0" + std::to_string(i + 1));
        CHECK(placements[i].build.location.x == Approx(xs[i]));
        CHECK(placements[i].build.scale.x == Approx(1.0));
        CHECK(placements[i].build.scale.y == Approx(1.0));
        CHECK(placements[i].build.scale.z == Approx(1.0 / 0.8));
    }
}

TEST_CASE("The number of panels in a gap is the rounded gap over the panel width, at least one", "[railing][assets]")
{
    Railing r = railingOf({{1.0, 1.0}, {4.0, 1.0}});
    r.panelAsset = "panel";
    const Project p = projectWith(r);
    const auto wide = placementsOf(p, std::nullopt, ItemSize{2.0, 0.03, 0.8});
    REQUIRE(wide.size() == 2);
    CHECK(wide[0].build.scale.x == Approx(1.5 / 2.0));
    const auto narrow = placementsOf(p, std::nullopt, ItemSize{0.6, 0.03, 0.8});
    REQUIRE(narrow.size() == 6);
    CHECK(narrow[0].build.scale.x == Approx(0.5 / 0.6));
}

TEST_CASE("Posts and panels count from 01 in run order over every run", "[railing][assets]")
{
    Railing r = railingOf({{1.0, 1.0}, {2.0, 1.0}, {2.0, 2.0}});
    r.postAsset = "baluster";
    r.panelAsset = "panel";
    const Project p = projectWith(r);
    const auto placements = placementsOf(p, kPost, kPanel);
    std::vector<std::string> posts;
    std::vector<std::string> panels;
    for (const RailingAssetPlacement& a : placements) (a.role == RailingAssetRole::Post ? posts : panels).push_back(a.object);
    // Each run is 1 m, one bay: a post at the start of each and one at the end of the last.
    CHECK(posts == std::vector<std::string>{"f1_rl1_Post_01", "f1_rl1_Post_02", "f1_rl1_Post_03"});
    CHECK(panels == std::vector<std::string>{"f1_rl1_Panel_01", "f1_rl1_Panel_02"});
    CHECK(placements[0].role == RailingAssetRole::Post);
}

TEST_CASE("A closed line stands no post twice at a corner", "[railing][assets]")
{
    Railing r = railingOf({{1.0, 1.0}, {3.0, 1.0}, {3.0, 3.0}, {1.0, 3.0}}, true);
    r.postAsset = "baluster";
    const Project p = projectWith(r);
    // Four runs of 2 m, two bays each: the start and the middle post of every run.
    CHECK(placementsOf(p, kPost, std::nullopt).size() == 8);
}

TEST_CASE("An asset with no size gives no placements", "[railing][assets]")
{
    Railing r = railingOf({{1.0, 1.0}, {4.0, 1.0}});
    r.postAsset = "baluster";
    r.panelAsset = "panel";
    const Project p = projectWith(r);
    CHECK(placementsOf(p, std::nullopt, std::nullopt).empty());
    CHECK(placementsOf(p, kPost, std::nullopt).size() == 3);
    CHECK(placementsOf(p, std::nullopt, kPanel).size() == 4);
    r.postAsset.reset();
    const Project none = projectWith(r);
    CHECK(placementsOf(none, kPost, std::nullopt).empty());
}

TEST_CASE("The role names are post and panel", "[railing][assets]")
{
    CHECK(railingAssetRoleName(RailingAssetRole::Post) == "post");
    CHECK(railingAssetRoleName(RailingAssetRole::Panel) == "panel");
}

TEST_CASE("The railing maker leaves out the posts an asset replaces", "[railing][assets]")
{
    registerStyle();
    Railing r = railingOf({{1.0, 1.0}, {4.0, 1.0}});
    r.style = "test_every_role";
    const std::size_t all = prismCount(makerOutput(projectWith(r), lookupOf(library())));
    // Three posts, a rail, a shoe, infill and glass.
    CHECK(all == 3 + 4);
    r.postAsset = "baluster";
    const PartOutput withPosts = makerOutput(projectWith(r), lookupOf(library()));
    CHECK(prismCount(withPosts) == all - 3);
    CHECK(withPosts.problems.empty());
    CHECK(withPosts.parts[0].collision.size() == 1);
}

TEST_CASE("The railing maker leaves out the infill and glass a panel asset replaces", "[railing][assets]")
{
    registerStyle();
    Railing r = railingOf({{1.0, 1.0}, {4.0, 1.0}});
    r.style = "test_every_role";
    r.panelAsset = "panel";
    const PartOutput out = makerOutput(projectWith(r), lookupOf(library()));
    // Posts, rail and shoe stay.
    CHECK(prismCount(out) == 3 + 2);
    r.postAsset = "baluster";
    const PartOutput both = makerOutput(projectWith(r), lookupOf(library()));
    CHECK(prismCount(both) == 2);
}

TEST_CASE("An asset that cannot be used leaves the style's own pieces and reports why", "[railing][assets]")
{
    registerStyle();
    Railing r = railingOf({{1.0, 1.0}, {4.0, 1.0}});
    r.style = "test_every_role";
    const std::size_t all = prismCount(makerOutput(projectWith(r), lookupOf(library())));

    r.postAsset = "gone";
    PartOutput out = makerOutput(projectWith(r), lookupOf(library()));
    CHECK(prismCount(out) == all);
    REQUIRE(out.problems.size() == 1);
    CHECK(out.problems[0].code == "missing_asset");
    CHECK(out.problems[0].severity == BuildSeverity::Error);
    CHECK(out.problems[0].object == "rl1");
    CHECK(out.problems[0].floor == "f1");
    CHECK(out.problems[0].step == "check");

    r.postAsset = "rusty";
    out = makerOutput(projectWith(r), lookupOf(library()));
    CHECK(prismCount(out) == all);
    REQUIRE(out.problems.size() == 1);
    CHECK(out.problems[0].code == "asset_broken");
    CHECK(out.problems[0].message.find("asset.blend is missing.") != std::string::npos);

    r.postAsset = "fresh";
    r.panelAsset = "panel";
    out = makerOutput(projectWith(r), lookupOf(library()));
    REQUIRE(out.problems.size() == 1);
    CHECK(out.problems[0].code == "asset_unmeasured");
    CHECK(out.problems[0].severity == BuildSeverity::Warning);
    // The panel asset is fine, so only the infill and glass go.
    CHECK(prismCount(out) == all - 2);
}

TEST_CASE("The same unusable asset for posts and panels is reported once", "[railing][assets]")
{
    Railing r = railingOf({{1.0, 1.0}, {4.0, 1.0}});
    r.postAsset = "gone";
    r.panelAsset = "gone";
    const PartOutput out = makerOutput(projectWith(r), lookupOf(library()));
    CHECK(out.problems.size() == 1);
}

TEST_CASE("Without a library the railing keeps the style's pieces and reports nothing", "[railing][assets]")
{
    registerStyle();
    Railing r = railingOf({{1.0, 1.0}, {4.0, 1.0}});
    r.style = "test_every_role";
    const std::size_t all = prismCount(makerOutput(projectWith(r), lookupOf(library())));
    r.postAsset = "baluster";
    r.panelAsset = "panel";
    const PartOutput out = makerOutput(projectWith(r), PartAssetLookup{});
    CHECK(prismCount(out) == all);
    CHECK(out.problems.empty());
}

TEST_CASE("The build lists railing assets once, places them and writes them into the job", "[railing][assets][job]")
{
    Railing r = railingOf({{1.0, 1.0}, {4.0, 1.0}});
    r.postAsset = "baluster";
    r.panelAsset = "panel";
    const Project p = projectWith(r);
    const BuildAssetSource source = library();
    const BuildPlan plan = makeBuildPlan(p, source);
    REQUIRE(plan.railingAssets.size() == plan.floors.size());
    REQUIRE(plan.railingAssets[0].size() == 3 + 4);
    int balusters = 0;
    int panels = 0;
    for (const BuildAsset& a : plan.assets) {
        balusters += a.id == "baluster";
        panels += a.id == "panel";
    }
    CHECK(balusters == 1);
    CHECK(panels == 1);
    for (const BuildProblem& problem : plan.problems) CHECK(problem.object != "rl1");

    const Json job = makeBuildJob(p, plan, BuildSettings{}, "D:/Projects/Flat", "job-1", "D:/Projects/Flat/build/result.json");
    const nlohmann::json json = nlohmann::json::parse(job.dump());
    CHECK(test::schemaProblem("blender-job.schema.json", json) == "");
    const nlohmann::json& entries = json["params"]["floors"][0]["railing_assets"];
    REQUIRE(entries.size() == 7);
    CHECK(test::schemaProblem("blender-job-railing-assets.schema.json", entries) == "");
    CHECK(entries[0]["role"] == "post");
    CHECK(entries[0]["object"] == "f1_rl1_Post_01");
    CHECK(entries[0]["asset"] == "baluster");
    CHECK(entries[6]["role"] == "panel");
    CHECK(entries[6]["object"] == "f1_rl1_Panel_04");
}

TEST_CASE("A floor with no railing assets has no railing_assets in the job", "[railing][assets][job]")
{
    const Project p = projectWith(railingOf({{1.0, 1.0}, {4.0, 1.0}}));
    const BuildAssetSource source = library();
    const BuildPlan plan = makeBuildPlan(p, source);
    CHECK(plan.railingAssets[0].empty());
    const Json job = makeBuildJob(p, plan, BuildSettings{}, "D:/Projects/Flat", "job-1", "D:/Projects/Flat/build/result.json");
    CHECK_FALSE(nlohmann::json::parse(job.dump())["params"]["floors"][0].contains("railing_assets"));
}

TEST_CASE("Unusable railing assets reach the build problems and stay out of the job", "[railing][assets][job]")
{
    Railing r = railingOf({{1.0, 1.0}, {4.0, 1.0}});
    r.postAsset = "gone";
    r.panelAsset = "fresh";
    const Project p = projectWith(r);
    const BuildAssetSource source = library();
    const BuildPlan plan = makeBuildPlan(p, source);
    CHECK(plan.railingAssets[0].empty());
    int missing = 0;
    int unmeasured = 0;
    for (const BuildProblem& problem : plan.problems) {
        if (problem.object != "rl1") continue;
        missing += problem.code == "missing_asset";
        unmeasured += problem.code == "asset_unmeasured";
    }
    CHECK(missing == 1);
    CHECK(unmeasured == 1);
    for (const BuildAsset& a : plan.assets) CHECK(a.id != "gone");
}

TEST_CASE("With no library the railings are built plain and nothing is listed", "[railing][assets][job]")
{
    Railing r = railingOf({{1.0, 1.0}, {4.0, 1.0}});
    r.postAsset = "baluster";
    const Project p = projectWith(r);
    const BuildPlan plan = makeBuildPlan(p, BuildAssetSource{});
    REQUIRE(plan.railingAssets.size() == plan.floors.size());
    CHECK(plan.railingAssets[0].empty());
}

TEST_CASE("The railing assets schema takes a post and refuses a bad entry", "[railing][assets][schema]")
{
    const nlohmann::json good = nlohmann::json::parse(R"([{"railing": "rl1", "role": "post", "object": "f1_rl1_Post_01",
        "asset": "baluster", "location": [1, -1, 0], "rotation_z": 0, "scale": [1, 1, 1.1]}])");
    CHECK(test::schemaProblem("blender-job-railing-assets.schema.json", good) == "");
    nlohmann::json bad = good;
    bad[0]["role"] = "rail";
    CHECK(test::schemaProblem("blender-job-railing-assets.schema.json", bad) != "");
    bad = good;
    bad[0]["scale"] = {1, 0, 1};
    CHECK(test::schemaProblem("blender-job-railing-assets.schema.json", bad) != "");
    bad = good;
    bad[0]["object"] = "f1_rl1_Rail_01";
    CHECK(test::schemaProblem("blender-job-railing-assets.schema.json", bad) != "");
    CHECK(test::schemaProblem("blender-job-railing-assets.schema.json", nlohmann::json::array()) != "");
}

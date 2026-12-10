#include "BuildFixtures.h"
#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/Collision.h>
#include <plynth/core/Materials.h>
#include <plynth/core/PlanPicture.h>
#include <plynth/core/StairAssets.h>
#include <plynth/core/StairRailings.h>
#include <plynth/core/Stairs.h>
#include <plynth/core/catalog/StairAssetInfo.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using Catch::Approx;

namespace {

// What the library says about a stair asset of this size and with the slots Wood and Metal and the parts rail and
// tread.
BuildAssetState stairState(const std::string& id, const ItemSize& size, bool broken = false)
{
    BuildAssetState state;
    state.blendFile = "D:/Library/assets/items/" + id + "/asset.blend";
    state.broken = broken;
    if (broken) state.problem = "asset.blend is missing.";
    state.size = size;
    state.materialNames = {"Wood", "Metal"};
    state.parts = std::vector<AssetPart>{{"rail", {"Metal"}, 40}, {"tread", {"Wood"}, 200}};
    return state;
}

// A source with a straight stair asset, a U stair asset and a broken one. The straight one is 1 by 3 by 3.2 m, the U
// one 2 by 3 by 3.2 m.
BuildAssetSource stairSource(double straightDepth = 3.0)
{
    return [straightDepth](std::string_view id) -> std::optional<BuildAssetState> {
        if (id == "oak_stair") return stairState("oak_stair", {1.0, straightDepth, 3.2});
        if (id == "u_stair") return stairState("u_stair", {2.0, 3.0, 3.2});
        if (id == "lost_stair") return stairState("lost_stair", {1.0, 3.0, 3.2}, true);
        return std::nullopt;
    };
}

// The stair asset of a library asset of that size, with its top step 3.2 m up.
StairAsset assetOf(const std::string& id, double width, double depth)
{
    StairAsset a;
    a.id = id;
    a.size = {width, depth, 3.2};
    a.top = 3.2;
    return a;
}

// A project with two floors (a rise of 3.2 m) and two stairs on the lower one: s1 a straight stair at (2, 1) and s2
// a U stair at (6, 1), both from assets.
Project stairProject()
{
    Project project = makeNewProject();
    Floor& f1 = project.plan.floors[0];
    f1.ceilingHeight = 3.0;
    f1.slabThickness = 0.2;
    Floor f2;
    f2.id = "f2";
    f2.name = "Floor 2";
    project.plan.floors.push_back(f2);
    Stair s1;
    s1.id = "s1";
    s1.type = "straight";
    s1.x = 2.0;
    s1.y = 1.0;
    s1.asset = assetOf("oak_stair", 1.0, 3.0);
    Stair s2;
    s2.id = "s2";
    s2.type = "u_shape";
    s2.x = 6.0;
    s2.y = 1.0;
    s2.asset = assetOf("u_stair", 2.0, 3.0);
    project.plan.floors[0].stairs = {s1, s2};
    clearMaterialDefaults(project);
    return project;
}

// The built stair of a plan with an id.
const StairBuild* stairOf(const BuildPlan& plan, const Id& id)
{
    for (const StairBuild& s : plan.floors[0].stairs) {
        if (s.id == id) return &s;
    }
    return nullptr;
}

// The problems of a build plan with a code and an object.
std::vector<BuildProblem> problemsOf(const BuildPlan& plan, const std::string& code, const Id& object)
{
    std::vector<BuildProblem> out;
    for (const BuildProblem& p : plan.problems) {
        if (p.code == code && p.object == object) out.push_back(p);
    }
    return out;
}

// The size of a built polygon's outline, square metres.
double areaOf(const WorldPolygon& polygon)
{
    return std::fabs(signedArea(polygon.outline));
}

// The job of a project and a build plan.
Json jobOf(const Project& project, const BuildPlan& plan, const std::filesystem::path& folder)
{
    return makeBuildJob(project, plan, BuildSettings{}, folder, "build-1a2b3c4d", folder / "result.json");
}

// The pixel of the picture at a plan position.
std::array<std::uint8_t, 3> pixelAt(const PlanPicture& picture, Vec2 position)
{
    const Vec2 p = planToPicture(picture, position);
    const int x = static_cast<int>(std::floor(p.x));
    const int y = static_cast<int>(std::floor(p.y));
    REQUIRE(x >= 0);
    REQUIRE(y >= 0);
    REQUIRE(x < picture.image.width);
    REQUIRE(y < picture.image.height);
    return picture.image.at(x, y);
}

}

TEST_CASE("a job with a straight and a U asset stair lists both assets and no steps", "[core][build][stairassets]")
{
    TempDir tmp("stair-asset-job");
    const Project project = stairProject();
    const BuildPlan plan = makeBuildPlan(project, stairSource(), sampleMaterialSource());

    const StairBuild* straight = stairOf(plan, "s1");
    const StairBuild* u = stairOf(plan, "s2");
    REQUIRE(straight);
    REQUIRE(u);
    CHECK(straight->steps.empty());
    CHECK(u->steps.empty());
    CHECK(areaOf(straight->hole) == Approx(1.0 * 3.0));
    CHECK(areaOf(u->hole) == Approx(2.0 * 3.0));
    REQUIRE(straight->asset);
    REQUIRE(u->asset);
    CHECK(straight->asset->id == "oak_stair");
    CHECK(straight->asset->scale.z == Approx(1.0));
    CHECK(straight->asset->hull.size() == 6);
    CHECK(u->asset->hull.empty());
    CHECK(problemsOf(plan, "missing_asset", "s1").empty());

    std::vector<std::string> assetIds;
    for (const BuildAsset& a : plan.assets) assetIds.push_back(a.id);
    CHECK(assetIds == std::vector<std::string>{"oak_stair", "u_stair"});

    const Json job = jobOf(project, plan, tmp.path());
    INFO(schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump())));
    REQUIRE(schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump())).empty());
    const Json& stairs = job["params"]["floors"][0]["stairs"];
    REQUIRE(stairs.size() == 2);
    for (const Json& s : stairs) {
        CHECK(s["steps"] == Json::array());
        REQUIRE(s.contains("asset"));
        CHECK(s["asset"]["scale"][0] == 1.0);
        CHECK(s["asset"]["scale"][1] == 1.0);
        CHECK(s["hole"]["outline"].size() >= 4);
    }
    CHECK(stairs[0]["asset"]["id"] == "oak_stair");
    CHECK(stairs[1]["asset"]["id"] == "u_stair");
    CHECK(stairs[0]["asset"]["rotation_z"].get<double>() == Approx(-std::numbers::pi));
    CHECK(stairs[0]["asset"]["location"][0].get<double>() == Approx(2.0));
    CHECK(stairs[0]["asset"]["location"][1].get<double>() == Approx(-2.5));
    std::vector<std::string> jobAssets;
    for (const Json& a : job["params"]["assets"]) jobAssets.push_back(a["id"]);
    CHECK(std::find(jobAssets.begin(), jobAssets.end(), "oak_stair") != jobAssets.end());
    CHECK(std::find(jobAssets.begin(), jobAssets.end(), "u_stair") != jobAssets.end());

    // Only the straight stair has a hull.
    int hulls = 0;
    for (const Json& entry : job["params"]["floors"][0]["collision"]) {
        if (entry["target"]["kind"] != "stair") continue;
        ++hulls;
        CHECK(entry["target"]["id"] == "s1");
        CHECK(entry["hulls"].size() == 1);
        CHECK(entry["pieces"].empty());
    }
    CHECK(hulls == 1);
}

TEST_CASE("the wedge hull of a straight asset stair rises to its top step", "[core][build][stairassets]")
{
    Project project = stairProject();
    project.plan.floors[0].stairs[0].asset->top = 3.0;
    project.plan.floors[0].stairs[0].asset->size.height = 3.2;
    const BuildPlan plan = makeBuildPlan(project, stairSource(), sampleMaterialSource());
    const StairBuild* straight = stairOf(plan, "s1");
    REQUIRE(straight);
    REQUIRE(straight->asset);
    // 3.0 m of top for a rise of 3.2 m is a scale of 1.0667.
    CHECK(straight->asset->scale.z == Approx(3.2 / 3.0));
    double top = -1e9;
    double bottom = 1e9;
    for (const Vec3& p : straight->asset->hull) {
        top = std::max(top, p.z);
        bottom = std::min(bottom, p.z);
    }
    CHECK(bottom == Approx(0.0));
    CHECK(top == Approx(3.2));
    // Its back edge is D further along the climb than its front edge: y runs from -1 down to -4.
    double minY = 1e9;
    double maxY = -1e9;
    for (const Vec3& p : straight->asset->hull) {
        minY = std::min(minY, p.y);
        maxY = std::max(maxY, p.y);
    }
    CHECK(maxY == Approx(-1.0));
    CHECK(minY == Approx(-4.0));

    // The collision of the floor has that one hull and no pieces for the stair.
    bool found = false;
    for (const CollisionShape& shape : plan.collision[0]) {
        if (shape.kind != CollisionTargetKind::Stair || shape.id != "s1") continue;
        found = true;
        CHECK(shape.pieces.empty());
        REQUIRE(shape.hulls.size() == 1);
        CHECK(shape.hulls[0].size() == 6);
    }
    CHECK(found);
}

TEST_CASE("an asset stair gets no side railing and its guard is open on the arrival piece", "[core][build][stairassets]")
{
    const Project project = stairProject();
    const BuildPlan plan = makeBuildPlan(project, stairSource(), sampleMaterialSource());
    int sides = 0;
    int guards = 0;
    for (const StairRailing& railing : plan.finish[0].railings) sides += railing.kind == "railing" ? 1 : 0;
    for (const StairRailing& railing : plan.finish[1].railings) guards += railing.kind == "guard" ? 1 : 0;
    CHECK(sides == 0);
    CHECK(guards == 2);

    // The same stairs from Plynth's types get side railings.
    Project plain = project;
    for (Stair& s : plain.plan.floors[0].stairs) s.asset.reset();
    const BuildPlan typed = makeBuildPlan(plain, stairSource(), sampleMaterialSource());
    int typedSides = 0;
    for (const StairRailing& railing : typed.finish[0].railings) typedSides += railing.kind == "railing" ? 1 : 0;
    CHECK(typedSides == 2);
}

TEST_CASE("a stair asset the library lacks builds the type, with its own hole and railings", "[core][build][stairassets]")
{
    TempDir tmp("stair-asset-missing");
    Project project = stairProject();
    Project typedProject = project;
    typedProject.plan.floors[0].stairs[0].asset.reset();
    const BuildPlan typed = makeBuildPlan(typedProject, stairSource(), sampleMaterialSource());

    BuildAssetSource without = [](std::string_view id) -> std::optional<BuildAssetState> {
        if (id == "u_stair") return stairState("u_stair", {2.0, 3.0, 3.2});
        return std::nullopt;
    };
    const BuildPlan plan = makeBuildPlan(project, without, sampleMaterialSource());
    const std::vector<BuildProblem> missing = problemsOf(plan, "missing_asset", "s1");
    REQUIRE(missing.size() == 1);
    CHECK(missing[0].severity == BuildSeverity::Error);
    CHECK(missing[0].floor == "f1");
    CHECK(missing[0].step == kCheckStep);
    CHECK(missing[0].message.find("oak_stair") != std::string::npos);

    const StairBuild* s1 = stairOf(plan, "s1");
    const StairBuild* typedS1 = stairOf(typed, "s1");
    REQUIRE(s1);
    REQUIRE(typedS1);
    CHECK_FALSE(s1->asset);
    CHECK_FALSE(s1->steps.empty());
    CHECK(s1->steps == typedS1->steps);
    CHECK(s1->hole == typedS1->hole);
    CHECK(stairOf(plan, "s2")->asset);

    int sides = 0;
    for (const StairRailing& railing : plan.finish[0].railings) {
        if (railing.kind == "railing" && railing.stair == "s1") ++sides;
    }
    CHECK(sides == 1);
    std::vector<std::string> assetIds;
    for (const BuildAsset& a : plan.assets) assetIds.push_back(a.id);
    CHECK(assetIds == std::vector<std::string>{"u_stair"});

    const Json job = jobOf(project, plan, tmp.path());
    REQUIRE(schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump())).empty());
    CHECK_FALSE(job["params"]["floors"][0]["stairs"][0].contains("asset"));
    CHECK_FALSE(job["params"]["floors"][0]["stairs"][0]["steps"].empty());

    // The same without any library.
    const BuildPlan noLibrary = makeBuildPlan(project, BuildAssetSource{}, sampleMaterialSource());
    CHECK(problemsOf(noLibrary, "missing_asset", "s1").size() == 1);
    CHECK_FALSE(stairOf(noLibrary, "s1")->asset);
    CHECK(project.plan.floors[0].stairs[0].asset);
}

TEST_CASE("a broken stair asset gives asset_broken and builds the type", "[core][build][stairassets]")
{
    Project project = stairProject();
    project.plan.floors[0].stairs[0].asset->id = "lost_stair";
    const BuildPlan plan = makeBuildPlan(project, stairSource(), sampleMaterialSource());
    const std::vector<BuildProblem> broken = problemsOf(plan, "asset_broken", "s1");
    REQUIRE(broken.size() == 1);
    CHECK(broken[0].severity == BuildSeverity::Error);
    CHECK(broken[0].message.find("asset.blend is missing.") != std::string::npos);
    CHECK_FALSE(stairOf(plan, "s1")->asset);
    CHECK_FALSE(stairOf(plan, "s1")->steps.empty());
}

TEST_CASE("a library size change gives stair_asset_resized and the plan's size still cuts the hole", "[core][build][stairassets]")
{
    const Project project = stairProject();
    const BuildPlan plan = makeBuildPlan(project, stairSource(3.5), sampleMaterialSource());
    const std::vector<BuildProblem> resized = problemsOf(plan, "stair_asset_resized", "s1");
    REQUIRE(resized.size() == 1);
    CHECK(resized[0].severity == BuildSeverity::Warning);
    CHECK(resized[0].floor == "f1");
    CHECK(problemsOf(plan, "stair_asset_resized", "s2").empty());
    CHECK(areaOf(stairOf(plan, "s1")->hole) == Approx(1.0 * 3.0));
    CHECK(problemsOf(makeBuildPlan(project, stairSource(), sampleMaterialSource()), "stair_asset_resized", "s1").empty());
}

TEST_CASE("an asset stair that stretches more than 10 percent says so in the build", "[core][build][stairassets]")
{
    Project project = stairProject();
    project.plan.floors[0].stairs[0].asset->top = 2.56;
    const BuildPlan plan = makeBuildPlan(project, stairSource(), sampleMaterialSource());
    const std::vector<BuildProblem> stretched = problemsOf(plan, "stair_asset_stretched", "s1");
    REQUIRE(stretched.size() == 1);
    CHECK(stretched[0].severity == BuildSeverity::Warning);
    CHECK(stairOf(plan, "s1")->asset->scale.z == Approx(1.1));
}

TEST_CASE("an asset stair's look reaches the job with build slots, and lost slots and parts are dropped", "[core][build][stairassets]")
{
    TempDir tmp("stair-asset-look");
    Project project = stairProject();
    StairAsset& look = *project.plan.floors[0].stairs[0].asset;
    look.materials = {{"Metal", "brushed_steel"}, {"Wood", "oak_planks"}, {"Glass", "tile"}};
    look.hiddenParts = {"rail", "tread", "wing"};
    const BuildPlan plan = makeBuildPlan(project, stairSource(), sampleMaterialSource());

    const StairBuild* built = stairOf(plan, "s1");
    REQUIRE(built);
    REQUIRE(built->asset);
    REQUIRE(built->asset->materials.size() == 2);
    CHECK(built->asset->materials[0].slot == "Metal");
    CHECK(built->asset->materials[0].material == "brushed_steel");
    CHECK(built->asset->materials[0].buildSlot == "Furniture_BrushedSteel");
    CHECK(built->asset->materials[1].buildSlot == "Furniture_OakPlanks");
    CHECK(built->asset->hiddenParts == std::vector<std::string>{"rail", "tread"});
    CHECK(problemsOf(plan, "stair_slot_missing", "s1").size() == 1);
    CHECK(problemsOf(plan, "stair_part_missing", "s1").size() == 1);

    const Json job = jobOf(project, plan, tmp.path());
    REQUIRE(schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump())).empty());
    const Json& asset = job["params"]["floors"][0]["stairs"][0]["asset"];
    CHECK(asset["materials"][0]["slot"] == "Metal");
    CHECK(asset["materials"][0]["build_slot"] == "Furniture_BrushedSteel");
    CHECK(asset["hidden_parts"] == Json::array({"rail", "tread"}));
    const Json& other = job["params"]["floors"][0]["stairs"][1]["asset"];
    CHECK_FALSE(other.contains("materials"));
    CHECK_FALSE(other.contains("hidden_parts"));
    std::vector<std::string> slotNames;
    for (const Json& slot : job["params"]["slots"]) slotNames.push_back(slot["name"]);
    CHECK(std::find(slotNames.begin(), slotNames.end(), "Furniture_OakPlanks") != slotNames.end());
    CHECK(std::find(slotNames.begin(), slotNames.end(), "Furniture_BrushedSteel") != slotNames.end());
}

TEST_CASE("a missing or broken look material is reported against the stair and left null", "[core][build][stairassets]")
{
    TempDir tmp("stair-asset-look-missing");
    Project project = stairProject();
    project.plan.floors[0].stairs[0].asset->materials = {{"Metal", "red_brick"}, {"Wood", "plaster"}};
    const BuildPlan plan = makeBuildPlan(project, stairSource(), sampleMaterialSource());

    const std::vector<BuildProblem> missing = problemsOf(plan, "missing_material", "s1");
    REQUIRE(missing.size() == 1);
    CHECK(missing[0].severity == BuildSeverity::Warning);
    CHECK(missing[0].floor == "f1");
    CHECK(missing[0].message.find("Stair s1") != std::string::npos);
    CHECK(missing[0].message.find("red_brick") != std::string::npos);
    CHECK(problemsOf(plan, "material_broken", "s1").size() == 1);

    const StairBuild* built = stairOf(plan, "s1");
    REQUIRE(built->asset);
    REQUIRE(built->asset->materials.size() == 2);
    CHECK(built->asset->materials[0].material.empty());
    CHECK(built->asset->materials[1].material.empty());

    const Json job = jobOf(project, plan, tmp.path());
    REQUIRE(schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump())).empty());
    const Json& asset = job["params"]["floors"][0]["stairs"][0]["asset"];
    CHECK(asset["materials"][0]["material"].is_null());
    CHECK(asset["materials"][1]["material"].is_null());
}

TEST_CASE("an asset stair gets no cheeks and a step light strip on it is left out with a warning", "[core][build][stairassets]")
{
    Project project = stairProject();
    project.plan.floors[0].stairs[0].cheeks = true;
    LightStrip strip;
    strip.id = "ls1";
    strip.kind = LightStripKind::Step;
    strip.stair = "s1";
    strip.z = 0.0;
    project.plan.floors[0].lightStrips = {strip};
    const BuildPlan plan = makeBuildPlan(project, stairSource(), sampleMaterialSource());

    const std::vector<BuildProblem> warning = problemsOf(plan, "light_strip_stair_asset", "ls1");
    REQUIRE(warning.size() == 1);
    CHECK(warning[0].severity == BuildSeverity::Warning);
    CHECK(warning[0].floor == "f1");
    CHECK(problemsOf(plan, "light_strip_stair_missing", "ls1").empty());
    CHECK(plan.stripLights[0].empty());
    for (const BuildPart& part : plan.floorParts[0]) {
        CHECK(part.object.find("Cheeks") == std::string::npos);
        CHECK(part.object.find("ls1") == std::string::npos);
    }

    // The type builds both of them.
    Project typed = project;
    typed.plan.floors[0].stairs[0].asset.reset();
    const BuildPlan plain = makeBuildPlan(typed, stairSource(), sampleMaterialSource());
    CHECK_FALSE(plain.stripLights[0].empty());
    bool cheeks = false;
    for (const BuildPart& part : plain.floorParts[0]) cheeks = cheeks || part.object.find("Cheeks") != std::string::npos;
    CHECK(cheeks);
}

TEST_CASE("the materials an asset stair uses are its look, not the stair material", "[core][materials][stairassets]")
{
    Project project = stairProject();
    setMaterialDefault(project.settings.materials, Surface::Stair, std::string("concrete"));
    const std::vector<std::string> before = materialsUsed(project);
    CHECK(std::find(before.begin(), before.end(), "concrete") == before.end());

    project.plan.floors[0].stairs[0].asset->materials = {{"Wood", "oak_planks"}};
    const std::vector<std::string> withLook = materialsUsed(project);
    CHECK(std::find(withLook.begin(), withLook.end(), "oak_planks") != withLook.end());
    CHECK(std::find(withLook.begin(), withLook.end(), "concrete") == withLook.end());

    project.plan.floors[0].stairs[0].asset.reset();
    const std::vector<std::string> typed = materialsUsed(project);
    CHECK(std::find(typed.begin(), typed.end(), "concrete") != typed.end());
    CHECK(std::find(typed.begin(), typed.end(), "oak_planks") == typed.end());
}

TEST_CASE("the plan picture draws an asset stair as its box with the asset's name", "[core][planpicture][stairassets]")
{
    const Project project = stairProject();
    Plan plan = project.plan;
    plan.floors[0].stairs.erase(plan.floors[0].stairs.begin() + 1);
    PlanPictureOptions options;
    options.longSide = 1200;
    const PlanPicture picture = drawPlanPicture(plan, plan.floors[0], nullptr, options);
    requireOk(picture.status);

    const auto it = std::find_if(picture.labels.begin(), picture.labels.end(), [](const PlanLabel& l) { return l.id == "s1"; });
    REQUIRE(it != picture.labels.end());
    CHECK(it->text == "s1 oak_stair");

    // The box is 1 m wide from x 1.5 to 2.5 and 3 m long from y 1 to 4.
    const auto edge = pixelAt(picture, {1.5, 2.5});
    CHECK(edge[2] >= 150);
    CHECK(edge[2] > edge[0] + 80);
    // Inside the box, off the walk line, the light paper shows: no dark step lines.
    const auto inside = pixelAt(picture, {1.8, 2.5});
    CHECK(inside[0] >= 150);
    const auto behind = pixelAt(picture, {1.8, 3.0});
    CHECK(behind[0] >= 150);

    // The floor above shows the box as its locked outline.
    const PlanPicture above = drawPlanPicture(plan, plan.floors[1], nullptr, options);
    requireOk(above.status);
    const auto outline = pixelAt(above, {1.5, 2.5});
    CHECK(outline[2] >= 150);
}

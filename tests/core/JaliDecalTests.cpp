#include "BuildFixtures.h"
#include "SchemaSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/BuildParts.h>
#include <plynth/core/Decals.h>
#include <plynth/core/Facade.h>
#include <plynth/core/JaliPatterns.h>
#include <plynth/core/PlanShapes.h>
#include <plynth/core/commands/OpeningCommands.h>
#include <plynth/core/commands/FacadeCommands.h>
#include <plynth/core/commands/ShapeCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// The square room project with the window o2 moved to fit its wall.
Project windowProject()
{
    Project p = test::buildProject();
    p.plan.floors[0].openings[1].offset = 2.0;
    return p;
}

// The part maker with this id.
const PartMaker* maker(std::string_view id)
{
    for (const PartMaker* m : allPartMakers()) {
        if (m->id() == id) return m;
    }
    return nullptr;
}

// What a maker gives for the first floor of a project.
PartOutput partsOf(std::string_view id, const Project& project, const PartAssetLookup& lookup = {})
{
    const PartMaker* found = maker(id);
    REQUIRE(found != nullptr);
    const std::vector<double> levels = floorElevations(project.plan);
    const std::vector<FloorBuild> floors;
    PartInput input;
    input.project = &project;
    input.floor = &project.plan.floors[0];
    input.floorIndex = 0;
    input.levels = &levels;
    input.floors = &floors;
    input.asset = lookup;
    return found->floorParts(input);
}

// The job of a build plan, checked against the job schema.
Json checkedJob(const Project& project, const BuildPlan& plan)
{
    const Json job = makeBuildJob(project, plan, BuildSettings{}, "D:/Projects/Flat", "job-1", "D:/Projects/Flat/build/result.json");
    INFO(job.dump().substr(0, 200));
    CHECK(test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump())) == "");
    return job;
}

// A wall decal on the first wall, on its right side.
Decal wallDecal()
{
    Decal d;
    d.decal = "decal_wall_crack";
    d.surface = DecalSurface::Wall;
    d.wall = "w1";
    d.side = WallSide::Right;
    d.x = 2.0;
    d.y = 0.0;
    d.z = 1.4;
    d.width = 0.5;
    d.height = 1.2;
    return d;
}

// The decal added to the first floor of a project, with its id.
Project withDecal(Decal decal)
{
    Project p = windowProject();
    AddDecalCommand add("f1", std::move(decal));
    REQUIRE(add.apply(p).ok());
    return p;
}

}

TEST_CASE("the jali patterns are registry entries and the picture is not one", "[core][jali]")
{
    std::vector<std::string> ids;
    for (const JaliPattern* pattern : allJaliPatterns()) ids.emplace_back(pattern->id());
    CHECK(std::is_sorted(ids.begin(), ids.end()));
    for (const char* id : {"floral", "hexagonal", "lattice", "perforated", "star"}) {
        INFO(id);
        CHECK(std::find(ids.begin(), ids.end(), id) != ids.end());
    }
    CHECK(findJaliPattern("image") == nullptr);
    CHECK(findJaliPattern("lattice") != nullptr);

    class Copy final : public JaliPattern {
    public:
        explicit Copy(std::string_view id) : id_(id) {}
        std::string_view id() const override { return id_; }
        std::string_view name() const override { return "Copy"; }
        std::string_view description() const override { return ""; }

    private:
        std::string id_;
    };
    CHECK_FALSE(registerJaliPattern(nullptr));
    CHECK_FALSE(registerJaliPattern(std::make_unique<Copy>("lattice")));
    CHECK_FALSE(registerJaliPattern(std::make_unique<Copy>("image")));
    CHECK_FALSE(registerJaliPattern(std::make_unique<Copy>("Bad-Id")));
    CHECK(allJaliPatterns().size() == ids.size());

    JaliFill jali;
    CHECK(checkJaliPattern(jali).ok());
    jali.pattern = "image";
    CHECK(checkJaliPattern(jali).ok());
    jali.pattern = "moire";
    const Status unknown = checkJaliPattern(jali);
    CHECK(unknown.code == ErrorCode::NotFound);
    CHECK(unknown.message.find("lattice") != std::string::npos);
}

TEST_CASE("the jali fill is registered and fits windows and plain openings", "[core][jali]")
{
    const OpeningFill* fill = findOpeningFill("jali");
    REQUIRE(fill != nullptr);
    CHECK(fill->fits(OpeningType::Window));
    CHECK(fill->fits(OpeningType::Plain));
    CHECK_FALSE(fill->fits(OpeningType::Door));
    CHECK_FALSE(fill->cornerGlass());
    CHECK(checkOpeningFill(std::string("jali"), OpeningType::Window).ok());
    CHECK(checkOpeningFill(std::string("jali"), OpeningType::Door).code == ErrorCode::InvalidValue);

    Project p = windowProject();
    CHECK(SetOpeningFillCommand("o2", std::string("jali")).apply(p).ok());
    CHECK(p.plan.floors[0].openings[1].fill == std::optional<std::string>("jali"));
    CHECK(SetOpeningFillCommand("o1", std::string("jali")).apply(p).code == ErrorCode::InvalidValue);
}

TEST_CASE("a jali opening goes to the worker with its values, the defaults when it has none", "[core][jali][buildjob]")
{
    Project p = windowProject();
    REQUIRE(SetOpeningFillCommand("o2", std::string("jali")).apply(p).ok());
    Json opening = checkedJob(p, makeBuildPlan(p, BuildAssetSource{}))["params"]["floors"][0]["openings"][1];
    CHECK(opening["fill"] == "jali");
    CHECK(opening["jali"]["pattern"] == "lattice");
    CHECK(opening["jali"]["image"].is_null());
    CHECK(opening["jali"]["thickness"] == Approx(0.05));
    CHECK(opening["jali"]["depth"] == Approx(0.05));

    JaliFill jali;
    jali.pattern = "image";
    jali.image = "patterns/screen.png";
    jali.thickness = 0.08;
    jali.depth = 0.03;
    REQUIRE(SetOpeningJaliCommand("o2", jali).apply(p).ok());
    opening = checkedJob(p, makeBuildPlan(p, BuildAssetSource{}))["params"]["floors"][0]["openings"][1];
    CHECK(opening["jali"]["pattern"] == "image");
    CHECK(opening["jali"]["image"] == "patterns/screen.png");
    CHECK(opening["jali"]["thickness"] == Approx(0.08));
    CHECK(opening["jali"]["depth"] == Approx(0.03));

    REQUIRE(SetOpeningJaliCommand("o2", std::nullopt).apply(p).ok());
    opening = checkedJob(p, makeBuildPlan(p, BuildAssetSource{}))["params"]["floors"][0]["openings"][1];
    CHECK_FALSE(opening.contains("jali"));
}

TEST_CASE("a jali asset that fits replaces the panel, and one that does not leaves it to Plynth", "[core][jali][partasset]")
{
    Project p = windowProject();
    JaliFill jali;
    PartAsset asset;
    asset.id = "screen_kit";
    asset.size = {1.0, 0.1, 1.0};
    jali.asset = asset;
    REQUIRE(SetOpeningJaliCommand("o2", jali).apply(p).ok());

    const BuildAssetSource source = [](std::string_view id) -> std::optional<BuildAssetState> {
        const std::string path = "D:/Library/assets/items/" + std::string(id) + "/asset.blend";
        if (id == "screen_kit") return BuildAssetState{path, false, "", {}, ItemSize{1.2, 0.05, 1.2}};
        if (id == "screen_big") return BuildAssetState{path, false, "", {}, ItemSize{4.0, 0.05, 1.2}};
        return std::nullopt;
    };
    Json floor = checkedJob(p, makeBuildPlan(p, source))["params"]["floors"][0];
    REQUIRE(floor.contains("part_assets"));
    bool found = false;
    for (const Json& entry : floor["part_assets"]) {
        if (entry["part"] == "o2" && entry["role"] == "jali") {
            found = true;
            CHECK(entry["asset"] == "screen_kit");
            CHECK(entry["kind"] == "jali");
        }
    }
    CHECK(found);

    p.plan.floors[0].openings[1].jali->asset->id = "screen_big";
    const BuildPlan unfit = makeBuildPlan(p, source);
    floor = checkedJob(p, unfit)["params"]["floors"][0];
    CHECK_FALSE(floor.contains("part_assets"));
    CHECK(std::any_of(unfit.problems.begin(), unfit.problems.end(),
                      [](const BuildProblem& problem) { return problem.code == "part_asset_cannot_fit"; }));
    CHECK(floor["openings"][1]["fill"] == "jali");
}

TEST_CASE("the jali maker is listed only for a plan with a jali asset", "[core][jali]")
{
    const PartMaker* jali = maker("jali");
    REQUIRE(jali != nullptr);
    Project p = windowProject();
    CHECK_FALSE(jali->listedFor(p));
    JaliFill values;
    PartAsset asset;
    asset.id = "screen_kit";
    asset.size = {1.0, 0.1, 1.0};
    values.asset = asset;
    REQUIRE(SetOpeningJaliCommand("o2", values).apply(p).ok());
    CHECK(jali->listedFor(p));
}

TEST_CASE("the decal library has entries with sizes the plan accepts", "[core][decal]")
{
    const std::vector<const DecalEntry*> all = allDecalEntries();
    CHECK(all.size() >= 12);
    std::set<std::string> ids;
    for (const DecalEntry* entry : all) {
        INFO(entry->id());
        CHECK(ids.insert(std::string(entry->id())).second);
        CHECK(std::find(std::begin(kDecalCategories), std::end(kDecalCategories), entry->category()) !=
              std::end(kDecalCategories));
        const DecalSurface surface = entry->fits(DecalSurface::Wall)    ? DecalSurface::Wall
                                     : entry->fits(DecalSurface::Floor) ? DecalSurface::Floor
                                                                        : DecalSurface::Ceiling;
        CHECK((entry->fits(DecalSurface::Wall) || entry->fits(DecalSurface::Floor) || entry->fits(DecalSurface::Ceiling)));
        std::optional<Decal> decal = newDecalOf(entry->id(), surface);
        REQUIRE(decal);
        decal->x = 1.0;
        decal->y = 1.0;
        if (surface == DecalSurface::Wall) {
            decal->wall = "w1";
            decal->side = WallSide::Right;
        }
        CHECK(checkDecalValues(*decal, {}).ok());
    }
    CHECK(newDecalOf("not_a_decal", DecalSurface::Wall) == std::nullopt);
    CHECK(findDecalEntry("decal_wall_crack") != nullptr);
    const auto rank = [](const DecalEntry* e) {
        return std::find(std::begin(kDecalCategories), std::end(kDecalCategories), e->category()) - std::begin(kDecalCategories);
    };
    CHECK(std::is_sorted(all.begin(), all.end(), [&rank](const DecalEntry* a, const DecalEntry* b) {
        return rank(a) != rank(b) ? rank(a) < rank(b) : a->id() < b->id();
    }));
}

TEST_CASE("a wall decal is one quad standing just off the face it is on", "[core][decal][parts]")
{
    const Project p = withDecal(wallDecal());
    const PartOutput out = partsOf("decals", p);
    REQUIRE(out.parts.size() == 1);
    CHECK(out.problems.empty());
    const BuildPart& part = out.parts[0];
    CHECK(part.kind == "decal");
    CHECK(part.id == p.plan.floors[0].decals[0].id);
    CHECK(part.object == "f1_" + part.id + "_Decal");
    REQUIRE(part.faces.size() == 1);
    const std::vector<Vec3>& quad = part.faces[0].outline;
    REQUIRE(quad.size() == 4);
    // The right side of w1 (plan +y) is world -y: the wall's centre line is at 0, its face at 0.1, the decal 3 mm off.
    for (const Vec3& corner : quad) CHECK(corner.y == Approx(-0.103));
    double zMin = 1e9, zMax = -1e9, xMin = 1e9, xMax = -1e9;
    for (const Vec3& corner : quad) {
        zMin = std::min(zMin, corner.z);
        zMax = std::max(zMax, corner.z);
        xMin = std::min(xMin, corner.x);
        xMax = std::max(xMax, corner.x);
    }
    CHECK(zMin == Approx(0.8));
    CHECK(zMax == Approx(2.0));
    CHECK(xMin == Approx(1.75));
    CHECK(xMax == Approx(2.25));
    // Anticlockwise seen from the front: the normal points away from the wall, toward world -y.
    const Vec3 a{quad[1].x - quad[0].x, quad[1].y - quad[0].y, quad[1].z - quad[0].z};
    const Vec3 b{quad[2].x - quad[0].x, quad[2].y - quad[0].y, quad[2].z - quad[0].z};
    const double normalY = a.z * b.x - a.x * b.z;
    CHECK(normalY < 0.0);
    CHECK(part.faces[0].slot.rfind("Decal|", 0) == 0);
    CHECK(part.faces[0].slot.find("decal_wall_crack") != std::string::npos);
    CHECK_FALSE(part.bevel);
}

TEST_CASE("a turned wall decal turns about the normal and a left side decal faces the other way", "[core][decal][parts]")
{
    Decal d = wallDecal();
    d.rotation = 90.0;
    d.side = WallSide::Left;
    const PartOutput out = partsOf("decals", withDecal(d));
    REQUIRE(out.parts.size() == 1);
    const std::vector<Vec3>& quad = out.parts[0].faces[0].outline;
    double zMin = 1e9, zMax = -1e9;
    for (const Vec3& corner : quad) {
        CHECK(corner.y == Approx(0.103));
        zMin = std::min(zMin, corner.z);
        zMax = std::max(zMax, corner.z);
    }
    CHECK(zMax - zMin == Approx(0.5));
}

TEST_CASE("floor and ceiling decals lie flat at the floor and under the ceiling", "[core][decal][parts]")
{
    Decal floorDecal;
    floorDecal.decal = "decal_oil_stain";
    floorDecal.surface = DecalSurface::Floor;
    floorDecal.x = 2.0;
    floorDecal.y = 2.0;
    floorDecal.z = 0.0;
    floorDecal.width = 0.8;
    floorDecal.height = 0.6;
    Project p = withDecal(floorDecal);
    Decal ceilingDecal = floorDecal;
    ceilingDecal.surface = DecalSurface::Ceiling;
    ceilingDecal.decal = "decal_ceiling_leak";
    REQUIRE(AddDecalCommand("f1", ceilingDecal).apply(p).ok());
    const PartOutput out = partsOf("decals", p);
    REQUIRE(out.parts.size() == 2);
    for (const Vec3& corner : out.parts[0].faces[0].outline) CHECK(corner.z == Approx(0.003));
    const double ceiling = p.plan.floors[0].ceilingHeight;
    for (const Vec3& corner : out.parts[1].faces[0].outline) CHECK(corner.z == Approx(ceiling - 0.003));
    const std::vector<Vec3>& quad = out.parts[0].faces[0].outline;
    const Vec3 a{quad[1].x - quad[0].x, quad[1].y - quad[0].y, 0.0};
    const Vec3 b{quad[2].x - quad[0].x, quad[2].y - quad[0].y, 0.0};
    CHECK(a.x * b.y - a.y * b.x > 0.0);
    CHECK(std::hypot(a.x, a.y) == Approx(0.8));
}

TEST_CASE("a decal whose wall is gone is left out with a warning", "[core][decal][parts]")
{
    Project p = withDecal(wallDecal());
    p.plan.floors[0].decals[0].wall = "w9";
    const PartOutput out = partsOf("decals", p);
    CHECK(out.parts.empty());
    REQUIRE(out.problems.size() == 1);
    CHECK(out.problems[0].code == "decal_wall_missing");
    CHECK(out.problems[0].severity == BuildSeverity::Warning);
    CHECK(out.problems[0].object == p.plan.floors[0].decals[0].id);
}

TEST_CASE("a decal asset that fits replaces the quad", "[core][decal][partasset]")
{
    Decal d = wallDecal();
    PartAsset asset;
    asset.id = "stain_mesh";
    asset.size = {0.5, 0.02, 1.2};
    d.asset = asset;
    const Project p = withDecal(d);
    const PartAssetLookup lookup = [](std::string_view id) -> std::optional<PartAssetState> {
        PartAssetState state;
        if (id == "stain_mesh") {
            state.size = ItemSize{0.5, 0.02, 1.2};
            return state;
        }
        return std::nullopt;
    };
    const PartOutput swapped = partsOf("decals", p, lookup);
    CHECK(swapped.parts.empty());
    REQUIRE(swapped.assets.size() == 1);
    CHECK(swapped.assets[0].role == "decal");
    CHECK(swapped.assets[0].kind == "decal");
    const PartOutput plain = partsOf("decals", p);
    CHECK(plain.parts.size() == 1);
}

TEST_CASE("the decal maker is listed only for a plan with decals", "[core][decal]")
{
    const PartMaker* decals = maker("decals");
    REQUIRE(decals != nullptr);
    CHECK_FALSE(decals->listedFor(windowProject()));
    CHECK(decals->listedFor(withDecal(wallDecal())));
}

TEST_CASE("the placement rules lay decals where they belong, the same each time", "[core][decal][rules]")
{
    std::vector<std::string> ids;
    for (const DecalRule* rule : allDecalRules()) ids.emplace_back(rule->id());
    for (const char* id : {"near_ground", "random_stains", "under_sills"}) CHECK(std::find(ids.begin(), ids.end(), id) != ids.end());

    const Project p = windowProject();
    const Floor& floor = p.plan.floors[0];
    const DecalRule* sills = findDecalRule("under_sills");
    REQUIRE(sills != nullptr);
    const DecalEntry* leak = findDecalEntry(sills->defaultDecal());
    REQUIRE(leak != nullptr);
    const std::vector<Decal> under = sills->place(floor, *leak, 1);
    REQUIRE(under.size() == 1);
    CHECK(under[0].wall == std::optional<Id>("w2"));
    // The window is on w2, whose room is on its right side, so the outside is the left.
    CHECK(under[0].side == std::optional<WallSide>(WallSide::Left));
    CHECK(under[0].z + under[0].height / 2.0 < 0.9);
    CHECK(under[0].z - under[0].height / 2.0 >= 0.0);
    CHECK(under[0].width <= 1.2 + 1e-9);

    const DecalRule* ground = findDecalRule("near_ground");
    REQUIRE(ground != nullptr);
    const DecalEntry* dirt = findDecalEntry(ground->defaultDecal());
    REQUIRE(dirt != nullptr);
    const std::vector<Decal> low = ground->place(floor, *dirt, 7);
    CHECK_FALSE(low.empty());
    CHECK(low.size() <= kMaxRuleDecals);
    for (const Decal& decal : low) {
        CHECK(decal.z == Approx(dirt->defaultHeight() / 2.0));
        CHECK(checkDecalValues(decal, {}).ok());
    }
    CHECK(ground->place(floor, *dirt, 7) == low);

    const DecalRule* stains = findDecalRule("random_stains");
    REQUIRE(stains != nullptr);
    const DecalEntry* damp = findDecalEntry(stains->defaultDecal());
    REQUIRE(damp != nullptr);
    CHECK(stains->place(floor, *damp, 3) == stains->place(floor, *damp, 3));
    for (const Decal& decal : stains->place(floor, *damp, 3)) CHECK(checkDecalValues(decal, {}).ok());
}

TEST_CASE("placing decals by a rule is one undo step with the same ids on redo", "[core][decal][rules][commands]")
{
    Project p = windowProject();
    PlaceDecalsCommand place("f1", "near_ground", "", 5);
    REQUIRE(place.apply(p).ok());
    const std::vector<Id> first = place.addedIds();
    REQUIRE_FALSE(first.empty());
    CHECK(p.plan.floors[0].decals.size() == first.size());
    CHECK(std::set<Id>(first.begin(), first.end()).size() == first.size());
    place.undo(p);
    CHECK(p.plan.floors[0].decals.empty());
    REQUIRE(place.apply(p).ok());
    CHECK(place.addedIds() == first);

    Project q = windowProject();
    CHECK(PlaceDecalsCommand("f1", "no_such_rule", "", 1).apply(q).code == ErrorCode::NotFound);
    CHECK(PlaceDecalsCommand("f1", "near_ground", "no_such_decal", 1).apply(q).code == ErrorCode::NotFound);
    CHECK(PlaceDecalsCommand("f9", "near_ground", "", 1).apply(q).code == ErrorCode::NotFound);
    CHECK(q.plan.floors[0].decals.empty());
}

#include "BuildFixtures.h"
#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/ArchDetails.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/PartAssets.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/Styles.h>
#include <plynth/core/Trim.h>
#include <plynth/core/TrimProfiles.h>
#include <plynth/core/commands/DetailCommands.h>
#include <plynth/core/commands/PartAssetCommands.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Matchers::WithinAbs;

namespace {

// The square fixture with room r1 of a type as a project.
Project squareRoom(const std::optional<std::string>& type = std::nullopt)
{
    Project p = test::squareProjectWithWalls();
    Room r;
    r.id = "r1";
    r.type = type;
    r.walls = {"w1", "w2", "w3", "w4"};
    p.plan.floors[0].rooms = {r};
    return p;
}

// The square project with a second floor of the same square on top, each with its room.
Project twoFloors()
{
    Project p = squareRoom(std::string("living"));
    Floor upper = test::squareFloorWithWalls();
    upper.id = "f2";
    upper.name = "Floor 2";
    for (std::size_t i = 0; i < upper.points.size(); ++i) upper.points[i].id = "q" + std::to_string(i + 1);
    for (std::size_t i = 0; i < upper.walls.size(); ++i) {
        Wall& w = upper.walls[i];
        w.id = "v" + std::to_string(i + 1);
        w.from = "q" + std::to_string(i + 1);
        w.to = "q" + std::to_string((i + 1) % 4 + 1);
    }
    Room r;
    r.id = "r2";
    r.type = std::string("bedroom");
    r.walls = {"v1", "v2", "v3", "v4"};
    upper.rooms = {r};
    p.plan.floors.push_back(upper);
    return p;
}

// The trim of the first floor with options.
std::vector<TrimBuild> trimWith(const Project& p, const TrimSettings& settings, const TrimOptions& options)
{
    const BuildPlan plan = makeBuildPlan(p, {});
    REQUIRE_FALSE(plan.floors.empty());
    return trimBuild(p.plan.floors[0], plan.floors[0], settings, {}, {}, options);
}

// The trim of one kind, or null.
const TrimBuild* kindOf(const std::vector<TrimBuild>& all, TrimKind kind)
{
    for (const TrimBuild& t : all) {
        if (t.kind == kind) return &t;
    }
    return nullptr;
}

// The first part of a kind among parts, or null.
const BuildPart* partOf(const std::vector<BuildPart>& parts, const std::string& kind)
{
    for (const BuildPart& part : parts) {
        if (part.kind == kind) return &part;
    }
    return nullptr;
}

// A part asset of a size.
PartAsset assetOf(const std::string& id, double width, double depth, double height)
{
    PartAsset a;
    a.id = id;
    a.size = {width, depth, height};
    return a;
}

}

TEST_CASE("materials get the bevel of what they are made of", "[core][details]")
{
    CHECK(bevelClassOf("brushed_steel") == BevelClass::Metal);
    CHECK(bevelClassOf("Aluminium_Frame") == BevelClass::Metal);
    CHECK(bevelClassOf("clear_glass") == BevelClass::Glass);
    CHECK(bevelClassOf("painted_wood") == BevelClass::Timber);
    CHECK(bevelClassOf("oak_planks") == BevelClass::Timber);
    CHECK(bevelClassOf("white_paint") == BevelClass::Plaster);
    CHECK(bevelClassOf("light_render") == BevelClass::Plaster);
    CHECK(bevelClassOf("red_brick") == BevelClass::Brick);
    CHECK(bevelClassOf("grey_tile") == BevelClass::Tile);
    CHECK(bevelClassOf("limestone_coping") == BevelClass::Stone);
    CHECK(bevelClassOf("concrete") == BevelClass::Concrete);
    CHECK(bevelClassOf("") == BevelClass::Other);
    CHECK(bevelClassOf("velvet") == BevelClass::Other);

    CHECK(materialBevel(BevelClass::Metal) < materialBevel(BevelClass::Timber));
    CHECK(materialBevel(BevelClass::Glass) < materialBevel(BevelClass::Metal));
    CHECK(materialBevel(BevelClass::Plaster) < materialBevel(BevelClass::Stone));
    CHECK_THAT(materialBevel(BevelClass::Stone), WithinAbs(0.005, 1e-12));
    CHECK_THAT(trimBevel("limestone"), WithinAbs(kMaxTrimBevel, 1e-12));
    CHECK_THAT(trimBevel("painted_wood"), WithinAbs(0.002, 1e-12));
    CHECK(bevelClassName(BevelClass::Concrete) == "concrete");
}

TEST_CASE("a bevelled outline cuts the outer corners and keeps the wall side and the held edge", "[core][details]")
{
    const double d = 0.018, h = 0.12;
    const std::vector<Vec2> box{{0.0, 0.0}, {d, 0.0}, {d, h}, {0.0, h}};
    CHECK(bevelledOutline(box, 0.0, false, false) == box);

    const std::vector<Vec2> skirting = bevelledOutline(box, 0.002, true, false);
    CHECK(skirting.size() == 5); // only the top front corner is cut
    const std::vector<Vec2> free = bevelledOutline(box, 0.002, false, false);
    CHECK(free.size() == 6);
    const std::vector<Vec2> cornice = bevelledOutline(box, 0.002, false, true);
    CHECK(cornice.size() == 5); // only the bottom front corner is cut
    for (const Vec2& p : free) {
        CHECK(p.x >= -1e-12);
        CHECK(p.x <= d + 1e-12);
        CHECK(p.y >= -1e-12);
        CHECK(p.y <= h + 1e-12);
    }
    // An edge too short for the chamfer keeps its corner.
    CHECK(bevelledOutline(box, 0.01, false, false).size() == 4);
}

TEST_CASE("wet and service rooms get no skirting or cornice unless the plan says so", "[core][details]")
{
    CHECK_FALSE(builtInRoomTrim(std::string("bathroom"), TrimKind::Skirting));
    CHECK_FALSE(builtInRoomTrim(std::string("Bathroom"), TrimKind::Cornice));
    CHECK_FALSE(builtInRoomTrim(std::string("garage"), TrimKind::Skirting));
    CHECK_FALSE(builtInRoomTrim(std::string("storage"), TrimKind::Cornice));
    CHECK(builtInRoomTrim(std::string("living"), TrimKind::Skirting));
    CHECK(builtInRoomTrim(std::string("kitchen"), TrimKind::Cornice));
    CHECK(builtInRoomTrim(std::nullopt, TrimKind::Skirting));
    CHECK(builtInRoomTrim(std::string("bathroom"), TrimKind::Casing));

    PlanDetails details;
    details.roomTypes.push_back({"bathroom", true, std::nullopt});
    CHECK(roomGetsTrim(details, std::string("bathroom"), TrimKind::Skirting));
    CHECK_FALSE(roomGetsTrim(details, std::string("bathroom"), TrimKind::Cornice));
    CHECK(findRoomTypeTrim(details, "bathroom") != nullptr);
    CHECK(findRoomTypeTrim(details, "kitchen") == nullptr);
}

TEST_CASE("the trim of a bathroom follows the room type rules only when the build asks", "[core][details][trim]")
{
    const Project bathroom = squareRoom(std::string("bathroom"));
    const TrimSettings settings;
    CHECK(kindOf(trimWith(bathroom, settings, {}), TrimKind::Skirting) != nullptr);

    TrimOptions options;
    options.details = &bathroom.plan.details;
    const std::vector<TrimBuild> ruled = trimWith(bathroom, settings, options);
    CHECK(kindOf(ruled, TrimKind::Skirting) == nullptr);
    CHECK(kindOf(ruled, TrimKind::Cornice) == nullptr);

    PlanDetails own;
    own.roomTypes.push_back({"bathroom", true, std::nullopt});
    options.details = &own;
    const std::vector<TrimBuild> withOwn = trimWith(bathroom, settings, options);
    CHECK(kindOf(withOwn, TrimKind::Skirting) != nullptr);
    CHECK(kindOf(withOwn, TrimKind::Cornice) == nullptr);
}

TEST_CASE("the trim bevel rounds the outer corners of the profile", "[core][details][trim]")
{
    const Project p = squareRoom(std::string("living"));
    TrimSettings settings;
    settings.skirting.profile = "square";
    settings.skirting.height = 0.1;
    settings.skirting.depth = 0.015;
    const std::vector<TrimBuild> sharp = trimWith(p, settings, {});
    const TrimBuild* plain = kindOf(sharp, TrimKind::Skirting);
    TrimOptions options;
    options.bevel = 0.001;
    const std::vector<TrimBuild> bevelled = trimWith(p, settings, options);
    const TrimBuild* rounded = kindOf(bevelled, TrimKind::Skirting);
    REQUIRE(plain != nullptr);
    REQUIRE(rounded != nullptr);
    REQUIRE_FALSE(plain->sweeps.empty());
    REQUIRE_FALSE(rounded->sweeps.empty());
    CHECK(rounded->sweeps.front().sections.front().size() == plain->sweeps.front().sections.front().size() + 2);
}

TEST_CASE("the new trim profiles are registered and fill their box", "[core][details][trimprofiles]")
{
    for (std::string_view id : {kShadowGapProfileId, kShadowGapBaseProfileId, kWeatheredProfileId, kSlabEdgeProfileId}) {
        INFO(id);
        const TrimProfile* profile = findTrimProfile(id);
        REQUIRE(profile != nullptr);
        CHECK(profile->builtIn());
        const std::vector<Vec2> out = profile->outline(0.12, 0.018);
        REQUIRE(out.size() >= 6);
        double maxX = 0.0, maxY = 0.0;
        for (const Vec2& p : out) {
            maxX = std::max(maxX, p.x);
            maxY = std::max(maxY, p.y);
        }
        CHECK_THAT(maxX, WithinAbs(0.018, 1e-9));
        CHECK_THAT(maxY, WithinAbs(0.12, 1e-9));
    }
}

TEST_CASE("plan details are checked", "[core][details]")
{
    test::requireOk(checkPlanDetails(PlanDetails{}, "/details"));
    CHECK(isDefaultDetails(PlanDetails{}));
    CHECK_FALSE(PlanDetails{}.coping.enabled);
    CHECK_FALSE(PlanDetails{}.slabEdge.enabled);

    PlanDetails thick;
    thick.coping.thickness = 0.5;
    CHECK(checkPlanDetails(thick, "/details").code == ErrorCode::InvalidValue);
    CHECK(checkPlanDetails(thick, "/details").where == "/details/coping/thickness");

    PlanDetails profile;
    profile.slabEdge.profile = "Slab Edge";
    CHECK(checkPlanDetails(profile, "").code == ErrorCode::InvalidValue);

    PlanDetails twice;
    twice.roomTypes.push_back({"bathroom", true, std::nullopt});
    twice.roomTypes.push_back({"bathroom", false, std::nullopt});
    CHECK(checkPlanDetails(twice, "").code == ErrorCode::InvalidValue);

    PlanDetails badAsset;
    badAsset.copingAsset = assetOf("stone coping", 1.0, 0.3, 0.05);
    CHECK(checkPlanDetails(badAsset, "").code == ErrorCode::InvalidValue);
}

TEST_CASE("plan details are written only when set and read back the same", "[core][details][json]")
{
    Plan plain = test::fullPlan();
    CHECK_FALSE(planToJson(plain).contains("details"));

    Plan plan = plain;
    plan.details.coping.enabled = true;
    plan.details.coping.overhang = 0.06;
    plan.details.coping.material = std::string("limestone");
    plan.details.slabEdge.enabled = true;
    plan.details.slabEdge.height = 0.3;
    plan.details.skirtingAsset = assetOf("oak_skirting", 1.2, 0.02, 0.12);
    plan.details.roomTypes.push_back({"bathroom", true, std::nullopt});
    const Json json = planToJson(plan);
    REQUIRE(json.contains("details"));
    CHECK(json["version"] == 18);
    CHECK(json["details"]["coping"]["material"] == "limestone");
    CHECK(json["details"]["assets"]["cornice"].is_null());
    CHECK(test::schemaProblem("plan.schema.json", nlohmann::json::parse(json.dump())) == "");

    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(read.plan == plan);
    CHECK_FALSE(read.migrated);
}

TEST_CASE("a plan 17 file reads with every detail off", "[core][details][json][migrate]")
{
    Json json = planToJson(test::fullPlan());
    json["version"] = 17;
    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(read.fileVersion == 17);
    CHECK(read.migrated);
    CHECK(read.plan.details == PlanDetails{});

    Json unknown = planToJson(test::fullPlan());
    unknown["details"] = Json::object();
    unknown["details"]["colour"] = "red";
    CHECK(planFromJson(unknown).status.code == ErrorCode::BadFile);
}

TEST_CASE("the details part offers a role for every detail", "[core][details][partasset]")
{
    Project p = squareRoom();
    const std::vector<PartAssetRoleOf> roles = partAssetRolesFor(p.plan, kDetailsPartId);
    REQUIRE(roles.size() == 6);
    for (std::string_view role : {kSkirtingRole, kCorniceRole, kCasingRole, kSillRole, kCopingRole, kSlabEdgeRole}) {
        INFO(role);
        CHECK(partAssetField(p.plan, kDetailsPartId, role) != nullptr);
    }
    CHECK(partAssetField(p.plan, kDetailsPartId, "railing") == nullptr);
    CHECK(partAssetField(p.plan, "r1", kSkirtingRole) == nullptr);

    SetPartAssetCommand set(Id(kDetailsPartId), std::string(kSkirtingRole), assetOf("oak_skirting", 1.2, 0.02, 0.12));
    test::requireOk(set.apply(p));
    REQUIRE(p.plan.details.skirtingAsset.has_value());
    CHECK(p.plan.details.skirtingAsset->id == "oak_skirting");
    set.undo(p);
    CHECK_FALSE(p.plan.details.skirtingAsset.has_value());
}

TEST_CASE("the detail commands change the details as one undo step", "[core][details][commands]")
{
    Project p = squareRoom();
    const Project before = p;
    PlanDetails details;
    details.coping.enabled = true;
    details.slabEdge.enabled = true;
    SetPlanDetailsCommand set(details);
    test::requireOk(set.apply(p));
    CHECK(p.plan.details == details);
    CHECK((set.changes() & Change::Settings) != 0);
    set.undo(p);
    CHECK(p == before);

    PlanDetails bad;
    bad.slabEdge.height = 5.0;
    SetPlanDetailsCommand refused(bad);
    CHECK(refused.apply(p).code == ErrorCode::InvalidValue);
    CHECK(p == before);

    SetRoomTypeTrimCommand room("bathroom", true, std::nullopt);
    test::requireOk(room.apply(p));
    REQUIRE(p.plan.details.roomTypes.size() == 1);
    CHECK(p.plan.details.roomTypes[0].skirting == std::optional<bool>(true));
    SetRoomTypeTrimCommand clear("bathroom", std::nullopt, std::nullopt);
    test::requireOk(clear.apply(p));
    CHECK(p.plan.details.roomTypes.empty());
    clear.undo(p);
    CHECK(p.plan.details.roomTypes.size() == 1);
}

TEST_CASE("a flat roof parapet gets a closed coping that reaches past both faces", "[core][details][parts]")
{
    Project p = squareRoom(std::string("living"));
    REQUIRE(p.plan.roof.type == "flat");
    REQUIRE(p.plan.roof.parapet > 0.0);
    CHECK(partOf(makeBuildPlan(p, {}).floorParts[0], "coping") == nullptr);

    p.plan.details.coping.enabled = true;
    const BuildPlan plan = makeBuildPlan(p, {});
    REQUIRE_FALSE(plan.floorParts.empty());
    const BuildPart* coping = partOf(plan.floorParts[0], "coping");
    REQUIRE(coping != nullptr);
    CHECK(coping->object == "f1_Roof01_Coping");
    CHECK(coping->bevel);
    REQUIRE(coping->bevelWidth.has_value());
    CHECK(*coping->bevelWidth > 0.0);
    REQUIRE_FALSE(coping->prisms.empty());

    double parapetTop = -1e9, parapetMinX = 1e9;
    for (const RoofBuild& roof : plan.floors[0].roofs) {
        for (const RoofFace& face : roof.faces) {
            if (face.part != RoofPart::Parapet) continue;
            for (const Vec3& v : face.outline) {
                parapetTop = std::max(parapetTop, v.z);
                parapetMinX = std::min(parapetMinX, v.x);
            }
        }
    }
    const PartPrism& prism = coping->prisms.front();
    CHECK_THAT(prism.top, WithinAbs(parapetTop + kCopingThickness, 1e-6));
    CHECK_THAT(prism.bottom, WithinAbs(parapetTop - kCopingEmbed, 1e-6));
    CHECK(prism.holes.size() == 1);
    double minX = 1e9;
    for (const Vec2& v : prism.outline) minX = std::min(minX, v.x);
    CHECK_THAT(minX, WithinAbs(parapetMinX - kCopingOverhang, 1e-4));

    Project pitched = p;
    pitched.plan.roof.type = "gable";
    CHECK(partOf(makeBuildPlan(pitched, {}).floorParts[0], "coping") == nullptr);
}

TEST_CASE("a slab edge band covers the slab under every upper floor", "[core][details][parts]")
{
    Project p = twoFloors();
    CHECK(partOf(makeBuildPlan(p, {}).floorParts[1], "slab_edge") == nullptr);

    p.plan.details.slabEdge.enabled = true;
    const BuildPlan plan = makeBuildPlan(p, {});
    REQUIRE(plan.floorParts.size() == 2);
    CHECK(partOf(plan.floorParts[0], "slab_edge") == nullptr);
    const BuildPart* edge = partOf(plan.floorParts[1], "slab_edge");
    REQUIRE(edge != nullptr);
    CHECK(edge->object == "f2_SlabEdge");
    REQUIRE_FALSE(edge->sweeps.empty());
    const SlabBuild& slab = plan.floors[0].slab;
    double low = 1e9, high = -1e9;
    for (const PartSweep& sweep : edge->sweeps) {
        for (const std::vector<Vec3>& section : sweep.sweep.sections) {
            for (const Vec3& v : section) {
                low = std::min(low, v.z);
                high = std::max(high, v.z);
            }
        }
    }
    CHECK_THAT(low, WithinAbs(slab.bottom, 1e-6));
    CHECK_THAT(high, WithinAbs(slab.bottom + kSlabEdgeHeight, 1e-6));
}

TEST_CASE("a skirting asset replaces the long runs and Plynth keeps the trim when it is missing", "[core][details][partasset]")
{
    Project p = squareRoom(std::string("living"));
    p.plan.details.skirtingAsset = assetOf("oak_skirting", 1.0, 0.015, 0.1);
    const BuildAssetSource source = [](std::string_view id) -> std::optional<BuildAssetState> {
        if (id == "oak_skirting") {
            return BuildAssetState{"D:/Library/assets/items/oak_skirting/asset.blend", false, "", {}, ItemSize{1.0, 0.015, 0.1}};
        }
        return std::nullopt;
    };
    const BuildPlan plan = makeBuildPlan(p, source);
    REQUIRE_FALSE(plan.partAssets.empty());
    const std::vector<PartAssetPlacement>& placed = plan.partAssets[0];
    const auto skirting = std::count_if(placed.begin(), placed.end(), [](const PartAssetPlacement& a) {
        return a.part == kDetailsPartId && a.role == kSkirtingRole;
    });
    CHECK(skirting >= 4);
    CHECK(kindOf(plan.finish[0].trim, TrimKind::Skirting) == nullptr);

    const BuildPlan missing = makeBuildPlan(p, {});
    CHECK(kindOf(missing.finish[0].trim, TrimKind::Skirting) != nullptr);
}

TEST_CASE("the sample styles bring their details", "[core][details][styles]")
{
    PlanDetails current;
    const std::optional<PlanDetails> modern = styleDetails("modern", current);
    REQUIRE(modern.has_value());
    CHECK(modern->slabEdge.enabled);
    CHECK(modern->coping.enabled);
    const std::optional<PlanDetails> cottage = styleDetails("cottage", current);
    REQUIRE(cottage.has_value());
    CHECK_THAT(cottage->coping.overhang, WithinAbs(0.06, 1e-12));
    const std::optional<PlanDetails> industrial = styleDetails("industrial", current);
    REQUIRE(industrial.has_value());
    CHECK_FALSE(industrial->coping.enabled);
    CHECK_FALSE(styleDetails("my_look", current).has_value());
}

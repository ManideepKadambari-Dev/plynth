#include "BuildFixtures.h"
#include "SchemaSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/Materials.h>
#include <plynth/core/OpeningAssets.h>
#include <plynth/core/Trim.h>
#include <plynth/core/commands/OpeningFitCommands.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Matchers::WithinAbs;

namespace {

// A door of 1.2 by 2.4 on w1 of the square fixture.
Opening bigDoor()
{
    Opening o = test::doorOn("w1", 2.0);
    o.id = "o1";
    o.width = 1.2;
    o.height = 2.4;
    return o;
}

// A window of a width and 1.2 high on w1 at offset 2.
Opening windowOf(double width)
{
    Opening o;
    o.id = "o2";
    o.wall = "w1";
    o.offset = 2.0;
    o.type = OpeningType::Window;
    o.width = width;
    o.height = 1.2;
    o.sill = 0.9;
    return o;
}

// The build of an opening on the square fixture.
OpeningBuild builtOn(const Floor& floor, const Opening& o)
{
    const OpeningBuildResult made = openingBuild(floor, o, 0.0);
    REQUIRE(made.status.ok());
    return made.opening;
}

// A source with a door, a window and a short window asset.
BuildAssetSource fitSource()
{
    return [](std::string_view id) -> std::optional<BuildAssetState> {
        const std::string path = "D:/Library/assets/items/" + std::string(id) + "/asset.blend";
        if (id == "door_a") return BuildAssetState{path, false, "", {}, ItemSize{0.9, 0.05, 2.1}};
        if (id == "win_a") return BuildAssetState{path, false, "", {}, ItemSize{0.6, 0.05, 1.2}};
        return std::nullopt;
    };
}

// The trim of one kind or null.
const TrimBuild* kindOf(const std::vector<TrimBuild>& all, TrimKind kind)
{
    for (const TrimBuild& t : all) {
        if (t.kind == kind) return &t;
    }
    return nullptr;
}

// The square room with the doors or windows given.
Project roomWith(const std::vector<Opening>& openings)
{
    Project p = test::squareProjectWithWalls();
    Room r;
    r.id = "r1";
    r.walls = {"w1", "w2", "w3", "w4"};
    p.plan.floors[0].rooms = {r};
    p.plan.floors[0].openings = openings;
    return p;
}

// The trim of the first floor of a project.
std::vector<TrimBuild> trimOf(const Project& p)
{
    const BuildPlan plan = makeBuildPlan(p, fitSource());
    REQUIRE_FALSE(plan.floors.empty());
    return trimBuild(p.plan.floors[0], plan.floors[0], p.settings.trim, {}, {});
}

// The length of every sweep's path added up.
double pathLength(const TrimBuild& t)
{
    double total = 0.0;
    for (const Sweep& s : t.sweeps) {
        for (std::size_t k = 1; k < s.sections.size(); ++k) {
            const Vec3& a = s.sections[k - 1].front();
            const Vec3& b = s.sections[k].front();
            total += std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y) + (b.z - a.z) * (b.z - a.z));
        }
    }
    return total;
}

}

TEST_CASE("A door asset in a larger opening is placed by each fit", "[openingfit]")
{
    const Floor floor = test::squareFloorWithWalls();
    const ItemSize size{0.9, 0.05, 2.1};
    Opening o = bigDoor();

    o.fit = OpeningFit::Stretch;
    OpeningBuild ob = builtOn(floor, o);
    const std::vector<OpeningAssetBuild> stretch = openingAssetBuilds(ob, 0.0, "d", size, true);
    REQUIRE(stretch.size() == 1);
    CHECK(stretch[0] == openingAssetBuild(ob, 0.0, "d", size, true));
    CHECK_THAT(std::fabs(stretch[0].scale.x), WithinAbs(1.2 / 0.9, 1e-12));
    CHECK_THAT(stretch[0].scale.z, WithinAbs(2.4 / 2.1, 1e-12));

    o.fit = OpeningFit::KeepProportions;
    ob = builtOn(floor, o);
    const std::vector<OpeningAssetBuild> keep = openingAssetBuilds(ob, 0.0, "d", size, true);
    REQUIRE(keep.size() == 1);
    const double s = std::min(1.2 / 0.9, 2.4 / 2.1);
    CHECK_THAT(std::fabs(keep[0].scale.x), WithinAbs(s, 1e-12));
    CHECK_THAT(keep[0].scale.y, WithinAbs(s, 1e-12));
    CHECK_THAT(keep[0].scale.z, WithinAbs(s, 1e-12));
    CHECK((keep[0].scale.x < 0.0) == (stretch[0].scale.x < 0.0));
    CHECK(keep[0].location == stretch[0].location);

    o.fit = OpeningFit::LeafOnly;
    ob = builtOn(floor, o);
    const std::vector<OpeningAssetBuild> leaf = openingAssetBuilds(ob, 0.0, "d", size, true);
    REQUIRE(leaf.size() == 1);
    CHECK_THAT(std::fabs(leaf[0].scale.x), WithinAbs((1.2 - 2.0 * kOpeningFrameWidth) / 0.9, 1e-6));
    CHECK_THAT(leaf[0].scale.y, WithinAbs(1.0, 1e-12));
    CHECK_THAT(leaf[0].scale.z, WithinAbs((2.4 - kOpeningFrameWidth) / 2.1, 1e-6));
    CHECK_THAT(leaf[0].location.z, WithinAbs(0.0, 1e-12));
    CHECK_THAT(leaf[0].location.x, WithinAbs(ob.centre.x, 1e-9));
}

TEST_CASE("A narrow window asset repeats across a wide window", "[openingfit]")
{
    const Floor floor = test::squareFloorWithWalls();
    Opening w = windowOf(1.8);
    w.fit = OpeningFit::Repeat;
    const OpeningBuild ob = builtOn(floor, w);
    const std::vector<OpeningAssetBuild> copies = openingAssetBuilds(ob, 3.0, "win", {0.6, 0.08, 1.2}, true);
    REQUIRE(copies.size() == 3);
    for (std::size_t k = 0; k < 3; ++k) {
        const double along = (static_cast<double>(k) - 1.0) * 0.6;
        CHECK_THAT(copies[k].location.x, WithinAbs(ob.centre.x + ob.tangent.x * along, 1e-9));
        CHECK_THAT(copies[k].location.y, WithinAbs(ob.centre.y + ob.tangent.y * along, 1e-9));
        CHECK_THAT(copies[k].location.z, WithinAbs(3.9, 1e-12));
        CHECK_THAT(copies[k].scale.x, WithinAbs(1.0, 1e-12));
        CHECK_THAT(copies[k].scale.z, WithinAbs(1.0, 1e-12));
        CHECK(copies[k].rotationZ == copies[0].rotationZ);
    }

    // Not a whole number of copies: the count rounds and each copy is stretched to its share.
    Opening wide = windowOf(1.5);
    wide.fit = OpeningFit::Repeat;
    const std::vector<OpeningAssetBuild> rounded =
        openingAssetBuilds(builtOn(floor, wide), 0.0, "win", {0.6, 0.08, 1.2}, true);
    REQUIRE(rounded.size() == 3);
    CHECK_THAT(rounded[0].scale.x, WithinAbs(0.5 / 0.6, 1e-12));
    Opening narrow = windowOf(0.3);
    narrow.fit = OpeningFit::Repeat;
    CHECK(openingAssetBuilds(builtOn(floor, narrow), 0.0, "win", {0.6, 0.08, 1.2}, true).size() == 1);
}

TEST_CASE("Mirrored doors keep their hinge in every fit", "[openingfit]")
{
    const Floor floor = test::squareFloorWithWalls();
    const ItemSize size{0.9, 0.05, 2.1};
    for (HingeEnd hinge : {HingeEnd::Start, HingeEnd::End}) {
        for (WallSide swing : {WallSide::Left, WallSide::Right}) {
            Opening o = bigDoor();
            o.hinge = hinge;
            o.swing = swing;
            const OpeningAssetBuild base = openingAssetBuild(builtOn(floor, o), 0.0, "d", size, true);
            for (OpeningFit fit : {OpeningFit::KeepProportions, OpeningFit::LeafOnly}) {
                o.fit = fit;
                const OpeningAssetBuild fitted = openingAssetBuilds(builtOn(floor, o), 0.0, "d", size, true).front();
                INFO(openingFitName(fit) << " " << hingeEndName(hinge) << " " << wallSideName(swing));
                CHECK((fitted.scale.x < 0.0) == (base.scale.x < 0.0));
                CHECK_THAT(fitted.rotationZ, WithinAbs(base.rotationZ, 1e-12));
            }
        }
    }
}

TEST_CASE("Depth moves the asset along right and the faces are flush", "[openingfit]")
{
    const Floor floor = test::squareFloorWithWalls();
    Opening o = bigDoor();
    const OpeningBuild plain = builtOn(floor, o);
    CHECK(plain.depth == 0.0);
    o.depth = 0.05;
    const OpeningBuild deep = builtOn(floor, o);
    CHECK(deep.depth == 0.05);
    const ItemSize size{1.2, 0.05, 2.4};
    for (OpeningFit fit : {OpeningFit::Stretch, OpeningFit::KeepProportions, OpeningFit::LeafOnly}) {
        o.fit = fit;
        o.depth = std::nullopt;
        const OpeningAssetBuild a = openingAssetBuilds(builtOn(floor, o), 0.0, "d", size, true).front();
        o.depth = 0.05;
        const OpeningAssetBuild b = openingAssetBuilds(builtOn(floor, o), 0.0, "d", size, true).front();
        CHECK_THAT(b.location.x - a.location.x, WithinAbs(deep.right.x * 0.05, 1e-12));
        CHECK_THAT(b.location.y - a.location.y, WithinAbs(deep.right.y * 0.05, 1e-12));
        CHECK(b.location.z == a.location.z);
    }
    CHECK(openingAssetBuild(deep, 0.0, "d", size, true).location.x == deep.centre.x);

    // A 0.05 deep fill in a 0.2 wall is flush when its middle is 0.075 off the centre line.
    const Opening any = bigDoor();
    const double out = openingDepthAt(OpeningFace::Outside, floor, any, 0.05);
    const double in = openingDepthAt(OpeningFace::Inside, floor, any, 0.05);
    CHECK_THAT(std::fabs(out), WithinAbs(0.075, 1e-12));
    CHECK_THAT(in, WithinAbs(-out, 1e-12));
    CHECK(out > 0.0);
    CHECK(openingDepthAt(OpeningFace::Centre, floor, any, 0.05) == 0.0);
    CHECK(openingDepthAt(OpeningFace::Outside, floor, any, 5.0) == 0.0);

    // With a room on one side the outside is the other.
    const Project p = roomWith({any});
    const Floor& withRoom = p.plan.floors[0];
    const OpeningRooms sides = openingRooms(withRoom, any);
    const double roomOut = openingDepthAt(OpeningFace::Outside, withRoom, any, 0.05);
    CHECK((roomOut > 0.0) == !(sides.right && !sides.left));
    CHECK(roomOut == -openingDepthAt(OpeningFace::Inside, withRoom, any, 0.05));
}

TEST_CASE("The Plynth frame follows the fit unless the opening says", "[openingfit]")
{
    Opening o = bigDoor();
    CHECK_FALSE(plynthFrameOn(o));
    o.fit = OpeningFit::LeafOnly;
    CHECK(plynthFrameOn(o));
    o.trim.frame = false;
    CHECK_FALSE(plynthFrameOn(o));
    o.fit = OpeningFit::Stretch;
    o.trim.frame = true;
    CHECK(plynthFrameOn(o));
    CHECK(openingFaceName(OpeningFace::Inside) == "inside");
    CHECK(openingFaceFromName("outside") == OpeningFace::Outside);
    CHECK_FALSE(openingFaceFromName("sideways").has_value());
}

TEST_CASE("A fitting that does not fit is refused with a plain sentence", "[openingfit]")
{
    Floor floor = test::squareFloorWithWalls();
    findWall(floor, "w1")->thickness = 0.1;
    const Opening door = bigDoor();
    Status s = checkOpeningFitting(floor, door, OpeningFit::Repeat, {}, std::nullopt);
    CHECK(s.code == ErrorCode::InvalidValue);
    CHECK(s.message == "Repeat fits windows only.");
    CHECK(checkOpeningFitting(floor, windowOf(1.8), OpeningFit::Repeat, {}, std::nullopt).ok());

    s = checkOpeningFitting(floor, door, OpeningFit::Stretch, {}, 0.3);
    CHECK(s.code == ErrorCode::InvalidValue);
    CHECK(s.message == "The depth 0.3 m is more than half the wall's thickness (0.1 m).");
    CHECK(checkOpeningFitting(floor, door, OpeningFit::Stretch, {}, 0.05).ok());
    CHECK(checkOpeningFitting(floor, door, OpeningFit::Stretch, {}, -0.05).ok());
    CHECK_FALSE(checkOpeningFitting(floor, door, OpeningFit::Stretch, {}, -0.06).ok());
    CHECK_FALSE(checkOpeningFitting(floor, door, OpeningFit::Stretch, {}, std::nan("")).ok());

    OpeningTrim trim;
    trim.casingProfile = "Not Good";
    CHECK_FALSE(checkOpeningFitting(floor, door, OpeningFit::Stretch, trim, std::nullopt).ok());
}

TEST_CASE("The fitting command sets, undoes and merges a drag", "[openingfit]")
{
    Project p = roomWith({bigDoor()});
    OpeningFitting fitting;
    fitting.fit = OpeningFit::LeafOnly;
    fitting.trim.casing = false;
    fitting.depth = 0.04;
    SetOpeningFittingCommand set("o1", fitting);
    const Project before = p;
    REQUIRE(set.apply(p).ok());
    const Opening& o = p.plan.floors[0].openings[0];
    CHECK(o.fit == OpeningFit::LeafOnly);
    CHECK(o.trim.casing == std::optional<bool>(false));
    CHECK(o.depth == std::optional<double>(0.04));
    CHECK(set.changes() == Change::Openings);
    CHECK(set.floorId() == "f1");
    test::requirePlanValid(p.plan);
    set.undo(p);
    CHECK(p == before);
    REQUIRE(set.apply(p).ok());

    SetOpeningFittingCommand missing("nope", fitting);
    const Project same = p;
    CHECK(missing.apply(p).code == ErrorCode::NotFound);
    CHECK(p == same);

    OpeningFitting refused = fitting;
    refused.depth = 0.5;
    SetOpeningFittingCommand tooDeep("o1", refused);
    CHECK(tooDeep.apply(p).code == ErrorCode::InvalidValue);
    CHECK(p == same);
    OpeningFitting repeat;
    repeat.fit = OpeningFit::Repeat;
    SetOpeningFittingCommand onDoor("o1", repeat);
    CHECK(onDoor.apply(p).code == ErrorCode::InvalidValue);
    CHECK(p == same);

    Project q = roomWith({bigDoor()});
    OpeningFitting a;
    a.depth = 0.01;
    OpeningFitting b;
    b.depth = 0.02;
    SetOpeningFittingCommand first("o1", a, 7);
    SetOpeningFittingCommand second("o1", b, 7);
    SetOpeningFittingCommand other("o1", b, 8);
    REQUIRE(first.apply(q).ok());
    REQUIRE(second.apply(q).ok());
    CHECK(first.mergeWith(second));
    CHECK_FALSE(first.mergeWith(other));
    first.undo(q);
    CHECK(q == roomWith({bigDoor()}));
    REQUIRE(first.apply(q).ok());
    CHECK(q.plan.floors[0].openings[0].depth == std::optional<double>(0.02));
    SetOpeningFittingCommand unkeyed("o1", a);
    SetOpeningFittingCommand next("o1", b);
    CHECK_FALSE(unkeyed.mergeWith(next));
}

TEST_CASE("Casing off on one door leaves the other doors alone", "[openingfit][trim]")
{
    Opening d1 = test::doorOn("w1", 1.0);
    d1.id = "o1";
    Opening d2 = test::doorOn("w3", 2.0);
    d2.id = "o2";
    Project p = roomWith({d1, d2});
    const std::vector<TrimBuild> both = trimOf(p);
    REQUIRE(kindOf(both, TrimKind::Casing) != nullptr);
    CHECK(kindOf(both, TrimKind::Casing)->sweeps.size() == 4);

    p.plan.floors[0].openings[0].trim.casing = false;
    const std::vector<TrimBuild> one = trimOf(p);
    REQUIRE(kindOf(one, TrimKind::Casing) != nullptr);
    CHECK(kindOf(one, TrimKind::Casing)->sweeps.size() == 2);

    // The skirting is no longer broken for the casing the door lacks.
    REQUIRE(kindOf(one, TrimKind::Skirting) != nullptr);
    REQUIRE(kindOf(both, TrimKind::Skirting) != nullptr);
    CHECK(pathLength(*kindOf(one, TrimKind::Skirting)) > pathLength(*kindOf(both, TrimKind::Skirting)) + 0.1);

    // Off for the project and on for one door gives that door's casing only.
    Project off = roomWith({d1, d2});
    off.settings.trim.casing.enabled = false;
    CHECK(kindOf(trimOf(off), TrimKind::Casing) == nullptr);
    off.plan.floors[0].openings[1].trim.casing = true;
    const std::vector<TrimBuild> onlyOne = trimOf(off);
    REQUIRE(kindOf(onlyOne, TrimKind::Casing) != nullptr);
    CHECK(kindOf(onlyOne, TrimKind::Casing)->sweeps.size() == 2);
}

TEST_CASE("A window sill can be turned off or on for one window", "[openingfit][trim]")
{
    Opening w1 = windowOf(1.2);
    w1.id = "o1";
    Opening w2 = windowOf(1.2);
    w2.id = "o2";
    w2.wall = "w3";
    Project p = roomWith({w1, w2});
    REQUIRE(kindOf(trimOf(p), TrimKind::Sill) != nullptr);
    CHECK(kindOf(trimOf(p), TrimKind::Sill)->sweeps.size() == 4);
    p.plan.floors[0].openings[1].trim.sill = false;
    CHECK(kindOf(trimOf(p), TrimKind::Sill)->sweeps.size() == 2);
    p.settings.trim.sill.enabled = false;
    p.plan.floors[0].openings[1].trim.sill = std::nullopt;
    CHECK(kindOf(trimOf(p), TrimKind::Sill) == nullptr);
    p.plan.floors[0].openings[0].trim.sill = true;
    REQUIRE(kindOf(trimOf(p), TrimKind::Sill) != nullptr);
    CHECK(kindOf(trimOf(p), TrimKind::Sill)->sweeps.size() == 2);
}

TEST_CASE("A casing can have its own profile and a missing one falls back", "[openingfit][trim]")
{
    Opening d1 = test::doorOn("w1", 1.0);
    d1.id = "o1";
    Opening d2 = test::doorOn("w3", 2.0);
    d2.id = "o2";
    Project p = roomWith({d1, d2});
    const std::vector<TrimBuild> plainAll = trimOf(p);
    const TrimBuild* plain = kindOf(plainAll, TrimKind::Casing);
    REQUIRE(plain != nullptr);
    CHECK_FALSE(plain->profileMissing);
    const std::vector<Vec3> plainSection = plain->sweeps[0].sections[0];

    p.plan.floors[0].openings[0].trim.casingProfile = "square";
    const std::vector<TrimBuild> ownAll = trimOf(p);
    const TrimBuild* own = kindOf(ownAll, TrimKind::Casing);
    REQUIRE(own != nullptr);
    CHECK(own->sweeps.size() == 4);
    CHECK_FALSE(own->profileMissing);
    CHECK(own->sweeps[0].sections[0] != plainSection);
    CHECK(own->sweeps[2].sections[0] == plain->sweeps[2].sections[0]);

    p.plan.floors[0].openings[0].trim.casingProfile = "not_installed";
    const std::vector<TrimBuild> missingAll = trimOf(p);
    const TrimBuild* missing = kindOf(missingAll, TrimKind::Casing);
    REQUIRE(missing != nullptr);
    CHECK(missing->profileMissing);
    CHECK(missing->sweeps.size() == 4);
    const BuildPlan plan = makeBuildPlan(p, fitSource());
    int warned = 0;
    for (const BuildProblem& problem : plan.problems) warned += problem.code == "trim_profile_missing" ? 1 : 0;
    CHECK(warned == 1);
}

TEST_CASE("The job carries depth, the Plynth frame and repeated assets", "[openingfit][buildjob]")
{
    Opening door = bigDoor();
    door.frame = "door_a";
    door.fit = OpeningFit::LeafOnly;
    door.depth = 0.04;
    Opening window = windowOf(1.8);
    window.wall = "w3";
    window.frame = "win_a";
    window.fit = OpeningFit::Repeat;
    Opening plain = test::doorOn("w2", 2.0);
    plain.id = "o3";
    const Project p = roomWith({door, window, plain});
    test::requirePlanValid(p.plan);
    const BuildPlan plan = makeBuildPlan(p, fitSource());
    REQUIRE(plan.finish[0].openingAssets.size() == 2);
    CHECK(plan.finish[0].openingAssets[0].repeats.empty());
    CHECK(plan.finish[0].openingAssets[1].repeats.size() == 2);

    const Json job = makeBuildJob(p, plan, BuildSettings{}, "D:/Projects/Flat", "job-1", "D:/Projects/Flat/build/result.json");
    CHECK(test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump())) == "");
    const Json& openings = job["params"]["floors"][0]["openings"];
    const Json& o1 = openings[0];
    CHECK(o1["depth"] == 0.04);
    CHECK(o1["plynth_frame"] == true);
    CHECK_FALSE(o1.contains("asset_repeats"));
    const Json& o2 = openings[1];
    CHECK_FALSE(o2.contains("depth"));
    CHECK_FALSE(o2.contains("plynth_frame"));
    REQUIRE(o2.contains("asset_repeats"));
    CHECK(o2["asset_repeats"].size() == 2);
    CHECK(o2["asset_repeats"][0]["id"] == "win_a");
    CHECK_FALSE(openings[2].contains("depth"));
    CHECK_FALSE(openings[2].contains("plynth_frame"));
    CHECK_FALSE(openings[2].contains("asset_repeats"));

    // A depth on a fill with no asset still reaches the worker.
    Project bare = roomWith({bigDoor()});
    bare.plan.floors[0].openings[0].depth = -0.03;
    const BuildPlan barePlan = makeBuildPlan(bare, fitSource());
    const Json bareJob =
        makeBuildJob(bare, barePlan, BuildSettings{}, "D:/Projects/Flat", "job-2", "D:/Projects/Flat/build/result.json");
    CHECK(test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(bareJob.dump())) == "");
    CHECK(bareJob["params"]["floors"][0]["openings"][0]["depth"] == -0.03);
}

TEST_CASE("A fit that finds no asset is reported once and does nothing", "[openingfit][buildjob]")
{
    Project p = roomWith({bigDoor()});
    p.plan.floors[0].openings[0].fit = OpeningFit::KeepProportions;
    BuildPlan plan = makeBuildPlan(p, fitSource());
    int found = 0;
    for (const BuildProblem& problem : plan.problems) {
        if (problem.code != "opening_fit_ignored") continue;
        ++found;
        CHECK(problem.severity == BuildSeverity::Warning);
        CHECK(problem.object == "o1");
    }
    CHECK(found == 1);
    CHECK(plan.finish[0].openingAssets.empty());

    p.plan.floors[0].openings[0].fit = OpeningFit::Stretch;
    plan = makeBuildPlan(p, fitSource());
    for (const BuildProblem& problem : plan.problems) CHECK(problem.code != "opening_fit_ignored");

    p.plan.floors[0].openings[0].fit = OpeningFit::KeepProportions;
    p.plan.floors[0].openings[0].frame = "door_a";
    plan = makeBuildPlan(p, fitSource());
    for (const BuildProblem& problem : plan.problems) CHECK(problem.code != "opening_fit_ignored");
    CHECK(plan.finish[0].openingAssets.size() == 1);
}

namespace {

// Where the fitting job for the Blender tests is kept.
std::filesystem::path fitFixtureFile()
{
    return std::filesystem::path(PLYNTH_TEST_DATA_DIR) / "buildjob" / "from_core_fit.json";
}

// The fitting job the Blender tests build: a door with the leaf only fit at the outside depth, a stretched window
// at the inside depth, a window with its proportions kept and a window repeated. Library paths are @LIBRARY@.
std::string fitFixtureText()
{
    Opening door = bigDoor();
    door.offset = 0.7;
    door.width = 0.9;
    door.height = 2.1;
    door.frame = "door_a";
    door.fit = OpeningFit::LeafOnly;
    door.depth = -0.05;
    Opening stretch = windowOf(0.7);
    stretch.id = "o2";
    stretch.offset = 1.7;
    stretch.frame = "win_a";
    stretch.fit = OpeningFit::Stretch;
    stretch.depth = 0.05;
    Opening keep = windowOf(0.8);
    keep.id = "o3";
    keep.offset = 2.5;
    keep.frame = "win_a";
    keep.fit = OpeningFit::KeepProportions;
    Opening repeat = windowOf(1.2);
    repeat.id = "o4";
    repeat.wall = "w3";
    repeat.offset = 2.0;
    repeat.frame = "win_a";
    repeat.fit = OpeningFit::Repeat;
    Project p = roomWith({door, stretch, keep, repeat});
    const BuildAssetSource source = [](std::string_view id) -> std::optional<BuildAssetState> {
        const std::string path = "C:/plynth-fixture/library/" + std::string(id) + "/asset.blend";
        if (id == "door_a") return BuildAssetState{path, false, "", {}, ItemSize{0.9, 0.05, 2.1}};
        if (id == "win_a") return BuildAssetState{path, false, "", {}, ItemSize{0.6, 0.05, 1.2}};
        return std::nullopt;
    };
    const BuildPlan plan = makeBuildPlan(p, source);
    const Json job = makeBuildJob(p, plan, BuildSettings{}, "@PROJECT@", "build-fixture", "@PROJECT@/build/result.json");
    std::string text = job.dump(2) + "\n";
    const std::string from = "C:/plynth-fixture/library";
    for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + 10)) text.replace(at, from.size(), "@LIBRARY@");
    return text;
}

}

TEST_CASE("the fitting job for the Blender tests matches the saved copy", "[openingfit][fixture]")
{
    const std::string text = fitFixtureText();
    CHECK(test::schemaProblemForText("blender-job.schema.json", text) == "");
    if (!std::filesystem::exists(fitFixtureFile())) SKIP("from_core_fit.json is written by the write-fixture run");
    INFO("Regenerate with the test case \"write the fitting job for the Blender tests\"");
    REQUIRE(test::readTextFile(fitFixtureFile()) == text);
}

TEST_CASE("write the fitting job for the Blender tests", "[.write-fixture]")
{
    std::ofstream(fitFixtureFile(), std::ios::binary | std::ios::trunc) << fitFixtureText();
    REQUIRE(std::filesystem::exists(fitFixtureFile()));
}

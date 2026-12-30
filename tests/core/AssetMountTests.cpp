#include "CatalogSupport.h"
#include "FakeBlender.h"
#include "SchemaSupport.h"
#include "SquareFixtures.h"

#include <plynth/core/Blender.h>
#include <plynth/core/Items.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/catalog/AssetImport.h>
#include <plynth/core/catalog/AssetMount.h>
#include <plynth/core/catalog/ItemAssets.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;
namespace fs = std::filesystem;

namespace {

constexpr MountFace kAllFaces[] = {MountFace::Top, MountFace::Bottom, MountFace::Back, MountFace::Front, MountFace::Left, MountFace::Right};

// A library, a fake Blender and an import context.
struct MountFixture {
    explicit MountFixture(const std::string& tag) : lib(tag)
    {
        exe = plynth::test::makeFakeBlender(lib.tmp.path() / "blender", "5.2.0");
        context.library = lib.paths;
        context.blender = inspectBlender(exe);
        context.run.scriptsFolder = plynth::test::makeFakeScripts(lib.tmp.path() / "scripts");
        context.removeOriginal = [](const fs::path& path) {
            std::error_code ec;
            fs::remove(path, ec);
            return Status{};
        };
    }

    // A request for a file in the temporary folder.
    ImportRequest request(const std::string& name) const
    {
        const fs::path file = lib.tmp.path() / "in" / pathFromUtf8(name);
        plynth::test::writeBytes(file, "o");
        ImportRequest r;
        r.source.file = file;
        return r;
    }

    AssetInfo info(const std::string& id) const
    {
        const AssetInfoRead read = readAssetInfo(lib.paths.assetItems / pathFromUtf8(id) / "info.json", id);
        plynth::test::requireOk(read.status);
        return read.info;
    }

    plynth::test::TestLibrary lib;
    fs::path exe;
    ImportContext context;
};

// A floor with one room and one item of asset "lamp" of 0.5 m each way in its middle.
Floor floorWithLamp()
{
    Floor f = plynth::test::squareFloorWithWalls();
    Room r;
    r.id = "r1";
    r.walls = {"w1", "w2", "w3", "w4"};
    f.rooms = {r};
    Item lamp;
    lamp.id = "i1";
    lamp.asset = "lamp";
    lamp.room = "r1";
    lamp.x = 2.0;
    lamp.y = 2.0;
    lamp.size = {0.5, 0.5, 0.5};
    f.items = {lamp};
    return f;
}

// A mount lookup that says every asset is fixed by this face.
AssetMountLookup fixedBy(std::optional<MountFace> face)
{
    return [face](std::string_view) -> std::optional<AssetMount> {
        AssetMount mount;
        mount.kind = MountKind::Ceiling;
        mount.face = face;
        mount.confidence = 0.9;
        return mount;
    };
}

// Says whether a list of problems holds one of this kind.
bool has(const std::vector<ItemProblem>& problems, ItemProblemKind kind)
{
    return std::any_of(problems.begin(), problems.end(), [&](const ItemProblem& p) { return p.kind == kind; });
}

}

TEST_CASE("the words of an asset say how it is fixed", "[core][mount]") {
    CHECK(mountKindFromWords("", {"lamp"}, {}, "Wooden Ceiling Lamp") == MountKind::Ceiling);
    CHECK(mountKindFromWords("", {"lamp"}, {}, "Tripple LED ceiling light") == MountKind::Ceiling);
    CHECK(mountKindFromWords("", {"lamp"}, {}, "Rattan pendant") == MountKind::Ceiling);
    CHECK(mountKindFromWords("", {"lamp"}, {}, "Crystal chandelier") == MountKind::Ceiling);
    CHECK(mountKindFromWords("", {"lamp"}, {}, "Wall Light") == MountKind::Wall);
    CHECK(mountKindFromWords("", {"lamp"}, {"light", "outdoor"}, "Exterior Wall Lamp Sconce") == MountKind::Wall);
    CHECK(mountKindFromWords("", {"lamp"}, {}, "Oslo Floor Lamp") == MountKind::Stand);
    CHECK(mountKindFromWords("", {}, {}, "Desk lamp") == MountKind::Stand);
    CHECK(mountKindFromWords("", {"lamp"}, {"light", "outdoor"}, "Bollard lighting") == MountKind::Stand);
    CHECK(mountKindFromWords("", {"lamp"}, {}, "Tube Light") == MountKind::Unknown);
    CHECK(mountKindFromWords("", {"sofa"}, {}, "Grey sofa") == MountKind::Unknown);
    CHECK(mountKindFromWords("", {}, {}, "TV wall unit") == MountKind::Unknown);
    CHECK(mountKindFromWords("", {}, {}, "Wall and ceiling light") == MountKind::Unknown);
    CHECK(mountKindFromWords("", {"mirror"}, {}, "Round wall mirror") == MountKind::Wall);

    SECTION("the store category comes first") {
        CHECK(mountKindFromWords("ceiling-light", {"lamp"}, {}, "Wall Light") == MountKind::Ceiling);
        CHECK(mountKindFromWords("wall-light", {}, {}, "Lamp") == MountKind::Wall);
        CHECK(mountKindFromWords("floor-lamp", {}, {}, "Lamp") == MountKind::Stand);
    }
    SECTION("tags come before the name") {
        CHECK(mountKindFromWords("", {}, {"pendant"}, "Wall Light") == MountKind::Ceiling);
    }
}

TEST_CASE("the names of kinds and faces round trip", "[core][mount]") {
    for (MountKind kind : {MountKind::Unknown, MountKind::Ceiling, MountKind::Wall, MountKind::Stand}) {
        CHECK(mountKindFromName(mountKindName(kind)) == kind);
    }
    for (MountFace face : kAllFaces) CHECK(mountFaceFromName(mountFaceName(face)) == face);
    CHECK_FALSE(mountKindFromName("floor").has_value());
    CHECK_FALSE(mountFaceFromName("up").has_value());
    CHECK(expectedMountFace(MountKind::Ceiling) == MountFace::Top);
    CHECK(expectedMountFace(MountKind::Wall) == MountFace::Back);
    CHECK(expectedMountFace(MountKind::Stand) == MountFace::Bottom);
    CHECK_FALSE(expectedMountFace(MountKind::Unknown).has_value());
}

TEST_CASE("quarter turns bring the mounting face where its kind needs it", "[core][mount]") {
    // A pendant with its rose at the bottom turns about Y, which keeps its front.
    CHECK(mountTurns(MountFace::Bottom, MountKind::Ceiling) == QuarterTurns{0, 180, 0});
    CHECK(mountTurns(MountFace::Top, MountKind::Ceiling) == QuarterTurns{0, 0, 0});
    // A wall light turns about Z and keeps its top up.
    CHECK(mountTurns(MountFace::Front, MountKind::Wall) == QuarterTurns{0, 0, 180});
    CHECK(mountTurns(MountFace::Left, MountKind::Wall) == QuarterTurns{0, 0, 270});
    CHECK(mountTurns(MountFace::Right, MountKind::Wall) == QuarterTurns{0, 0, 90});
    // A wall light lying on its back plate stands up with a quarter about X.
    CHECK(mountTurns(MountFace::Bottom, MountKind::Wall) == QuarterTurns{90, 0, 0});
    CHECK(mountTurns(MountFace::Top, MountKind::Stand) == QuarterTurns{0, 180, 0});
    CHECK(mountTurns(MountFace::Back, MountKind::Unknown) == QuarterTurns{0, 0, 0});

    for (MountKind kind : {MountKind::Ceiling, MountKind::Wall, MountKind::Stand}) {
        for (MountFace face : kAllFaces) {
            INFO(mountKindName(kind) << " " << mountFaceName(face));
            CHECK(turnedFace(face, mountTurns(face, kind)) == *expectedMountFace(kind));
        }
    }
    CHECK(turnedFace(MountFace::Front, {0, 0, 90}) == MountFace::Right);
    CHECK(turnedFace(MountFace::Back, {90, 0, 0}) == MountFace::Top);
}

TEST_CASE("a turned light stays at the same place on the model", "[core][mount]") {
    AssetLight light;
    light.type = "spot";
    light.offset = {0.1, -0.1, 0.7};
    light.facing = {0.0, 0.0, 1.0};
    const AssetLight turned = turnedLight(light, {0, 180, 0}, 0.9, 0.9);
    CHECK(turned.offset[0] == Approx(-0.1));
    CHECK(turned.offset[1] == Approx(-0.1));
    CHECK(turned.offset[2] == Approx(0.2));
    CHECK(turned.facing[0] == Approx(0.0).margin(1e-12));
    CHECK(turned.facing[2] == Approx(-1.0));
    CHECK(turned.type == "spot");

    // A wall light lying on its back, 0.1 high, stands up 0.3 high: its bulb near the top of the box moves forward.
    AssetLight lying;
    lying.offset = {0.0, 0.0, 0.08};
    lying.facing = {0.0, 0.0, 1.0};
    const AssetLight standing = turnedLight(lying, {90, 0, 0}, 0.1, 0.3);
    CHECK(standing.offset[0] == Approx(0.0).margin(1e-12));
    CHECK(standing.offset[1] == Approx(-0.03));
    CHECK(standing.offset[2] == Approx(0.15));
    CHECK(standing.facing[1] == Approx(-1.0));
}

TEST_CASE("a turned piece keeps its place on the model and its box turns", "[core][mount]") {
    AssetPiece piece;
    piece.centre = {0.0, 0.0, 0.08};
    piece.size = {0.2, 0.3, 0.02};
    piece.area = 0.5;
    const AssetPiece standing = turnedPiece(piece, {90, 0, 0}, 0.1, 0.3);
    CHECK(standing.centre[0] == Approx(0.0).margin(1e-12));
    CHECK(standing.centre[1] == Approx(-0.03));
    CHECK(standing.centre[2] == Approx(0.15));
    CHECK(standing.size[0] == Approx(0.2));
    CHECK(standing.size[1] == Approx(0.02));
    CHECK(standing.size[2] == Approx(0.3));
    CHECK(standing.area == Approx(0.5));
}

TEST_CASE("a mount round trips through its file form and bad values are refused", "[core][mount]") {
    AssetMount mount;
    mount.kind = MountKind::Wall;
    mount.face = MountFace::Front;
    mount.confidence = 0.42;
    mount.turns = {0, 0, 180};
    mount.applied = {90, 0, 0};
    mount.reason = "The largest flat face that does not glow is the front.";
    AssetMount read;
    plynth::test::requireOk(mountFromJson(mountToJson(mount), "/mount", read));
    CHECK(read == mount);
    CHECK(mountProposesTurn(read));
    CHECK(mountUnsure(read));
    CHECK_FALSE(mountNeedsTurn(read));
    read.confidence = kMountApplyConfidence;
    CHECK(mountNeedsTurn(read));
    CHECK_FALSE(mountUnsure(read));

    Json none = mountToJson(AssetMount{});
    CHECK(none["face"].is_null());
    plynth::test::requireOk(mountFromJson(none, "/mount", read));
    CHECK_FALSE(read.face.has_value());
    CHECK_FALSE(mountNeedsTurn(read));
    CHECK_FALSE(mountUnsure(read));

    Json bad = mountToJson(mount);
    bad["face"] = "up";
    CHECK(mountFromJson(bad, "/mount", read).where == "/mount/face");
    bad = mountToJson(mount);
    bad["turns"] = Json::array({0, 45, 0});
    CHECK(mountFromJson(bad, "/mount", read).where == "/mount/turns");
    bad = mountToJson(mount);
    bad["confidence"] = 1.5;
    CHECK(mountFromJson(bad, "/mount", read).code == ErrorCode::BadFile);
    bad = mountToJson(mount);
    bad["extra"] = 1;
    CHECK(mountFromJson(bad, "/mount", read).where == "/mount/extra");
    bad = mountToJson(mount);
    bad["kind"] = "floor";
    CHECK(mountFromJson(bad, "/mount", read).where == "/mount/kind");
}

TEST_CASE("a mount follows its asset when the asset is turned", "[core][mount]") {
    AssetMount mount;
    mount.kind = MountKind::Ceiling;
    mount.face = MountFace::Bottom;
    mount.confidence = 0.9;
    mount.turns = mountTurns(MountFace::Bottom, MountKind::Ceiling);
    const AssetMount after = turnedMount(mount, mount.turns);
    CHECK(after.face == MountFace::Top);
    CHECK(after.turns == QuarterTurns{0, 0, 0});
    CHECK_FALSE(mountNeedsTurn(after));

    const AssetMount sideways = turnedMount(mount, {90, 0, 0});
    CHECK(sideways.face == MountFace::Back);
    CHECK(mountNeedsTurn(sideways));
}

TEST_CASE("a ceiling or wall item whose asset hangs by another face is reported as wrong_mount", "[core][mount][items]") {
    CHECK(itemProblemName(ItemProblemKind::WrongMount) == "wrong_mount");
    Floor f = floorWithLamp();
    Item& lamp = f.items[0];

    SECTION("a standing item is never checked") {
        CHECK_FALSE(has(checkItem(f, lamp, {}, {}, fixedBy(MountFace::Bottom)), ItemProblemKind::WrongMount));
    }
    SECTION("from the ceiling") {
        lamp.onCeiling = true;
        lamp.z = ceilingItemZ(f, lamp);
        const std::vector<ItemProblem> wrong = checkItem(f, lamp, {}, {}, fixedBy(MountFace::Bottom));
        REQUIRE(has(wrong, ItemProblemKind::WrongMount));
        CHECK(wrong.back().message.find("plynth assets mount lamp --apply") != std::string::npos);
        CHECK_FALSE(has(checkItem(f, lamp, {}, {}, fixedBy(MountFace::Top)), ItemProblemKind::WrongMount));
        CHECK_FALSE(has(checkItem(f, lamp, {}, {}, fixedBy(std::nullopt)), ItemProblemKind::WrongMount));
        CHECK_FALSE(has(checkItem(f, lamp), ItemProblemKind::WrongMount));
        CHECK(has(itemProblems(f, {}, {}, fixedBy(MountFace::Back)), ItemProblemKind::WrongMount));
    }
    SECTION("on a wall") {
        lamp.wall = "w1";
        CHECK(has(checkItem(f, lamp, {}, {}, fixedBy(MountFace::Top)), ItemProblemKind::WrongMount));
        CHECK_FALSE(has(checkItem(f, lamp, {}, {}, fixedBy(MountFace::Back)), ItemProblemKind::WrongMount));
    }
    SECTION("a mount the check is not sure of says nothing") {
        lamp.onCeiling = true;
        lamp.z = ceilingItemZ(f, lamp);
        const AssetMountLookup unsure = [](std::string_view) -> std::optional<AssetMount> {
            AssetMount mount;
            mount.kind = MountKind::Ceiling;
            mount.face = MountFace::Right;
            mount.confidence = 0.009;
            return mount;
        };
        CHECK_FALSE(has(checkItem(f, lamp, {}, {}, unsure), ItemProblemKind::WrongMount));
    }
    SECTION("a missing asset says nothing") {
        lamp.onCeiling = true;
        const AssetMountLookup nothing = [](std::string_view) -> std::optional<AssetMount> { return std::nullopt; };
        CHECK_FALSE(has(checkItem(f, lamp, {}, {}, nothing), ItemProblemKind::WrongMount));
    }
}

TEST_CASE("the mount lookup reads the mount from info.json and sees a change", "[core][mount][items]") {
    plynth::test::TestLibrary lib("mount-lookup");
    AssetInfo info = lib.add("lamp", "Lamp", {}, {}, true);
    const AssetMountLookup lookup = assetMountLookupFor(*lib.catalog);
    CHECK_FALSE(lookup("lamp").has_value());
    CHECK_FALSE(lookup("missing").has_value());

    AssetMount mount;
    mount.kind = MountKind::Ceiling;
    mount.face = MountFace::Bottom;
    info.mount = mount;
    const fs::path file = lib.paths.assetItems / "lamp" / "info.json";
    plynth::test::requireOk(writeAssetInfo(file, info));
    std::error_code ec;
    fs::last_write_time(file, fs::last_write_time(file, ec) + std::chrono::seconds(2), ec);
    REQUIRE(lookup("lamp").has_value());
    CHECK(lookup("lamp")->face == MountFace::Bottom);
    CHECK(plynth::test::schemaProblem("asset-info.schema.json", nlohmann::json::parse(plynth::test::readTextFile(file))).empty());
    CHECK(readAssetInfo(file, "lamp").info.mount == info.mount);
}

TEST_CASE("an import asks for the mount check, keeps what it found and turns when it is sure", "[core][mount][import]") {
    MountFixture f("mount-import");

    SECTION("a ceiling lamp is turned by the cleanup") {
        ImportRequest request = f.request("pendant.obj");
        request.name = "Rattan pendant";
        const ImportOutcome outcome = importAsset(*f.lib.catalog, f.context, request);
        plynth::test::requireOk(outcome.status);
        REQUIRE(outcome.mount.has_value());
        CHECK(outcome.mount->kind == MountKind::Ceiling);
        CHECK(outcome.mount->face == MountFace::Top);
        CHECK(outcome.mount->applied == QuarterTurns{0, 180, 0});
        CHECK_FALSE(mountNeedsTurn(*outcome.mount));
        CHECK(outcome.mountPreview.empty());
        CHECK(f.info(outcome.assetId).mount == outcome.mount);
    }
    SECTION("keep orientation only proposes, with a picture") {
        ImportRequest request = f.request("sconce.obj");
        request.name = "Wall sconce";
        request.autoMount = false;
        const ImportOutcome outcome = importAsset(*f.lib.catalog, f.context, request);
        plynth::test::requireOk(outcome.status);
        REQUIRE(outcome.mount.has_value());
        CHECK(outcome.mount->kind == MountKind::Wall);
        CHECK(outcome.mount->face == MountFace::Front);
        CHECK(outcome.mount->turns == QuarterTurns{0, 0, 180});
        CHECK(outcome.mount->applied == QuarterTurns{0, 0, 0});
        CHECK(outcome.mountPreview == f.lib.paths.assetItems / "sconce" / "mount_preview.png");
        CHECK(fs::is_regular_file(outcome.mountPreview));
        const fs::path info = f.lib.paths.assetItems / "sconce" / "info.json";
        CHECK(plynth::test::schemaProblem("asset-info.schema.json", nlohmann::json::parse(plynth::test::readTextFile(info))).empty());
    }
    SECTION("an import that turns the model itself is never turned again") {
        ImportRequest request = f.request("pendant.obj");
        request.name = "Pendant";
        request.rotateX = 90;
        const ImportOutcome outcome = importAsset(*f.lib.catalog, f.context, request);
        plynth::test::requireOk(outcome.status);
        REQUIRE(outcome.mount.has_value());
        CHECK(outcome.mount->applied == QuarterTurns{0, 0, 0});
        CHECK(mountNeedsTurn(*outcome.mount));
    }
    SECTION("an asset with no words for its mount is only checked") {
        const ImportOutcome outcome = importAsset(*f.lib.catalog, f.context, f.request("chair.obj"));
        plynth::test::requireOk(outcome.status);
        REQUIRE(outcome.mount.has_value());
        CHECK(outcome.mount->kind == MountKind::Unknown);
        CHECK_FALSE(outcome.mount->face.has_value());
    }
}

TEST_CASE("the cleanup and thumbnail jobs carry the mount request and validate", "[core][mount][schema]") {
    plynth::test::TempDir tmp("mount-job");
    CleanupJob cleanup;
    cleanup.sourceFile = tmp.path() / "lamp.fbx";
    cleanup.format = "fbx";
    cleanup.assetId = "lamp";
    cleanup.outputFolder = tmp.path() / "item";
    const fs::path result = tmp.path() / "result.json";
    CHECK_FALSE(makeCleanupJob(cleanup, "lamp-1a2b3c4d", result)["params"].contains("mount"));
    cleanup.mount = MountRequest{MountKind::Ceiling, true, tmp.path() / "item" / "mount_preview.png"};
    const Json job = makeCleanupJob(cleanup, "lamp-1a2b3c4d", result);
    CHECK(job["params"]["mount"]["kind"] == "ceiling");
    CHECK(job["params"]["mount"]["apply"] == true);
    CHECK(plynth::test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump())).empty());

    ThumbnailJob thumb;
    thumb.blendFile = tmp.path() / "asset.blend";
    thumb.outputFile = tmp.path() / "thumb.png";
    thumb.mount = MountRequest{MountKind::Wall, false, {}};
    const Json thumbJob = makeThumbnailJob(thumb, "lamp-1a2b3c4d", result);
    CHECK_FALSE(thumbJob["params"]["mount"].contains("apply"));
    CHECK_FALSE(thumbJob["params"]["mount"].contains("preview_file"));
    CHECK(plynth::test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(thumbJob.dump())).empty());
}

TEST_CASE("checkAssetMount keeps the proposal and reorientAsset applies it with the lights", "[core][mount][orient]") {
    MountFixture f("mount-check");
    ImportRequest request = f.request("pendant.obj");
    request.name = "Rattan pendant";
    request.autoMount = false;
    plynth::test::requireOk(importAsset(*f.lib.catalog, f.context, request).status);
    AssetInfo info = f.info("pendant");
    AssetLight light;
    light.offset = {0.0, 0.0, 0.7};
    light.facing = {0.0, 0.0, 1.0};
    AssetLight second = light;
    second.offset = {0.1, 0.0, 0.6};
    info.lights = {light, second};
    info.mount.reset();
    plynth::test::requireOk(writeAssetInfo(f.lib.paths.assetItems / "pendant" / "info.json", info));

    const ImportOutcome checked = checkAssetMount(*f.lib.catalog, f.context, "pendant");
    plynth::test::requireOk(checked.status);
    REQUIRE(checked.mount.has_value());
    CHECK(checked.mount->kind == MountKind::Ceiling);
    CHECK(checked.mount->face == MountFace::Bottom);
    CHECK(checked.mount->turns == QuarterTurns{0, 180, 0});
    CHECK(fs::is_regular_file(checked.mountPreview));
    CHECK(f.info("pendant").mount == checked.mount);

    const double heightBefore = f.info("pendant").size.height;
    const QuarterTurns turns = checked.mount->turns;
    const ImportOutcome turned = reorientAsset(*f.lib.catalog, f.context, "pendant", turns[0], turns[1], turns[2]);
    plynth::test::requireOk(turned.status);
    const AssetInfo after = f.info("pendant");
    REQUIRE(after.mount.has_value());
    CHECK(after.mount->face == MountFace::Top);
    CHECK_FALSE(mountNeedsTurn(*after.mount));
    REQUIRE(after.lights.size() == 2);
    CHECK(after.lights[0].facing[2] == Approx(-1.0));
    CHECK(after.lights[0].offset[2] == Approx(heightBefore / 2.0 - (0.7 - heightBefore / 2.0) + (after.size.height - heightBefore) / 2.0));
    CHECK(after.lights[1].facing[2] == Approx(-1.0));
    CHECK(after.lights[1].offset[2] == Approx(heightBefore / 2.0 - (0.6 - heightBefore / 2.0) + (after.size.height - heightBefore) / 2.0));
    CHECK_FALSE(fs::exists(f.lib.paths.assetItems / "pendant" / "mount_preview.png"));

    CHECK(checkAssetMount(*f.lib.catalog, f.context, "nothing").status.code == ErrorCode::NotFound);
}

TEST_CASE("turns for a front and a top put those sides in place", "[core][mount][orient]") {
    int pairs = 0;
    for (const MountFace front : kAllFaces) {
        for (const MountFace top : kAllFaces) {
            const std::optional<QuarterTurns> turns = turnsForFrontAndTop(front, top);
            if (front == top || mountFaceName(front) == mountFaceName(top)) {
                CHECK_FALSE(turns);
                continue;
            }
            const bool opposite = (front == MountFace::Top && top == MountFace::Bottom) ||
                                  (front == MountFace::Bottom && top == MountFace::Top) ||
                                  (front == MountFace::Front && top == MountFace::Back) ||
                                  (front == MountFace::Back && top == MountFace::Front) ||
                                  (front == MountFace::Left && top == MountFace::Right) ||
                                  (front == MountFace::Right && top == MountFace::Left);
            if (opposite) {
                CHECK_FALSE(turns);
                continue;
            }
            REQUIRE(turns);
            ++pairs;
            CHECK(turnedFace(front, *turns) == MountFace::Front);
            CHECK(turnedFace(top, *turns) == MountFace::Top);
        }
    }
    CHECK(pairs == 24);
}

TEST_CASE("an asset that already faces right needs no turn and a lying one needs one", "[core][mount][orient]") {
    CHECK(*turnsForFrontAndTop(MountFace::Front, MountFace::Top) == QuarterTurns{0, 0, 0});
    CHECK(*turnsForFrontAndTop(MountFace::Left, MountFace::Top) == QuarterTurns{0, 0, 90});
    CHECK(*turnsForFrontAndTop(MountFace::Right, MountFace::Top) == QuarterTurns{0, 0, 270});
    CHECK(*turnsForFrontAndTop(MountFace::Back, MountFace::Top) == QuarterTurns{0, 0, 180});
    const QuarterTurns lying = *turnsForFrontAndTop(MountFace::Bottom, MountFace::Front);
    CHECK(turnedFace(MountFace::Bottom, lying) == MountFace::Front);
    CHECK(turnedFace(MountFace::Front, lying) == MountFace::Top);
}

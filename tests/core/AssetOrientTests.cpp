#include "CatalogSupport.h"
#include "FakeBlender.h"
#include "SchemaSupport.h"

#include <plynth/core/Blender.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/catalog/AssetImport.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace plynth;
namespace fs = std::filesystem;

namespace {

// A library, a fake Blender and an import context.
struct OrientFixture {
    explicit OrientFixture(const std::string& tag, const std::string& mode = "") : lib(tag)
    {
        exe = plynth::test::makeFakeBlender(lib.tmp.path() / "blender", "5.2.0", mode);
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

    fs::path infoFile(const std::string& id) const { return lib.paths.assetItems / pathFromUtf8(id) / "info.json"; }

    plynth::test::TestLibrary lib;
    fs::path exe;
    ImportContext context;
};

// Checks JSON text of a Json value against a published schema.
std::string schemaProblemOf(const char* schema, const Json& json)
{
    return plynth::test::schemaProblem(schema, nlohmann::json::parse(json.dump()));
}

// Rewrites a file with new JSON.
void writeJson(const fs::path& file, const Json& json)
{
    std::ofstream(file, std::ios::binary | std::ios::trunc) << json.dump(2);
}

// The result of one cleanup job run by the fake, read back.
AssetJobOutput fakeCleanup(OrientFixture& f, Json& resultOut)
{
    CleanupJob job;
    job.sourceFile = f.lib.tmp.path() / "chair.obj";
    plynth::test::writeBytes(job.sourceFile, "o");
    job.format = "obj";
    job.assetId = "chair";
    job.outputFolder = f.lib.tmp.path() / "work" / "item";
    fs::create_directories(job.outputFolder);
    BlenderRunOptions options = f.context.run;
    options.factoryStartup = true;
    const BlenderJobRun run = runBlenderJob(f.exe, makeCleanupJob(job, "chair-00000001", f.lib.tmp.path() / "work" / "result.json"),
                                            f.lib.tmp.path() / "work", options);
    plynth::test::requireOk(run.status);
    resultOut = run.result;
    return readCleanupResult(run.result, "chair-00000001");
}

}

TEST_CASE("an import request with bad turns or bake size is refused", "[core][import][orient]") {
    OrientFixture f("orient-refuse", "hang");
    ImportRequest request = f.request("chair.obj");

    SECTION("turn about X") {
        request.rotateX = 45;
        CHECK(importAsset(*f.lib.catalog, f.context, request).status.code == ErrorCode::InvalidValue);
        request.rotateX = 360;
        CHECK(importAsset(*f.lib.catalog, f.context, request).status.code == ErrorCode::InvalidValue);
        request.rotateX = -90;
        CHECK(importAsset(*f.lib.catalog, f.context, request).status.code == ErrorCode::InvalidValue);
    }
    SECTION("turn about Y") {
        request.rotateY = 100;
        CHECK(importAsset(*f.lib.catalog, f.context, request).status.code == ErrorCode::InvalidValue);
    }
    SECTION("bake size") {
        for (const int size : {100, 128, 300, 1000, 16384, -1024}) {
            request.bakeSize = size;
            CHECK(importAsset(*f.lib.catalog, f.context, request).status.code == ErrorCode::InvalidValue);
        }
    }
    CHECK(f.lib.catalog->assetCount() == 0);
}

TEST_CASE("an import with turns and a bake size passes them to the job and keeps the parts", "[core][import][orient]") {
    OrientFixture f("orient-import");
    ImportRequest request = f.request("bed.obj");
    request.rotateX = 90;
    request.rotateY = 180;
    request.rotateZ = 270;
    request.bakeSize = 2048;
    request.surfaceBake = false;
    const ImportOutcome outcome = importAsset(*f.lib.catalog, f.context, request);
    plynth::test::requireOk(outcome.status);

    const fs::path folder = f.lib.paths.assetItems / "bed";
    CHECK(plynth::test::readTextFile(folder / "asset.blend") == "FAKEBLEND:turn=90,180,270");
    const AssetInfoRead read = readAssetInfo(f.infoFile("bed"), "bed");
    plynth::test::requireOk(read.status);
    REQUIRE(read.info.parts.has_value());
    REQUIRE(read.info.parts->size() == 1);
    CHECK((*read.info.parts)[0].name == "fake_part");
    CHECK((*read.info.parts)[0].materials == std::vector<std::string>{"Fake"});
    CHECK((*read.info.parts)[0].triangles == 12);
    CHECK(read.info.size.height == 0.5);
    CHECK(plynth::test::schemaProblem("asset-info.schema.json", nlohmann::json::parse(plynth::test::readTextFile(f.infoFile("bed")))).empty());
    CHECK(f.lib.catalog->rescan().needsRefresh.empty());
}

TEST_CASE("the cleanup job carries the turns and the surface bake and validates", "[core][import][orient][schema]") {
    plynth::test::TempDir tmp("orient-job");
    CleanupJob cleanup;
    cleanup.sourceFile = tmp.path() / "bed.fbx";
    cleanup.format = "fbx";
    cleanup.assetId = "bed";
    cleanup.outputFolder = tmp.path() / "item";
    const fs::path result = tmp.path() / "result.json";

    const Json plain = makeCleanupJob(cleanup, "bed-1a2b3c4d", result);
    CHECK(plain["params"]["rotate_x"] == 0);
    CHECK(plain["params"]["rotate_y"] == 0);
    CHECK(plain["params"]["surface_bake"] == true);
    CHECK_FALSE(plain["params"].contains("convert_glb"));
    CHECK(schemaProblemOf("blender-job.schema.json", plain).empty());
    cleanup.convertGlb = true;
    const Json withGlb = makeCleanupJob(cleanup, "bed-1a2b3c4d", result);
    CHECK(withGlb["params"]["convert_glb"] == true);
    CHECK(schemaProblemOf("blender-job.schema.json", withGlb).empty());
    cleanup.convertGlb = false;

    cleanup.rotateX = 270;
    cleanup.rotateY = 90;
    cleanup.surfaceBake = false;
    const Json turned = makeCleanupJob(cleanup, "bed-1a2b3c4d", result);
    CHECK(turned["params"]["rotate_x"] == 270);
    CHECK(turned["params"]["rotate_y"] == 90);
    CHECK(turned["params"]["surface_bake"] == false);
    CHECK(schemaProblemOf("blender-job.schema.json", turned).empty());

    cleanup.rotateX = 45;
    CHECK_FALSE(schemaProblemOf("blender-job.schema.json", makeCleanupJob(cleanup, "bed-1a2b3c4d", result)).empty());
}

TEST_CASE("a cleanup result with parts and a uv map is read and checked", "[core][import][orient][schema]") {
    OrientFixture f("orient-result");
    Json result;
    const AssetJobOutput out = fakeCleanup(f, result);
    plynth::test::requireOk(out.header.status);
    REQUIRE(out.parts.size() == 1);
    CHECK(out.parts[0].name == "fake_part");
    CHECK(schemaProblemOf("blender-result.schema.json", result).empty());
    CHECK(out.materialMaps[0].uvMap.empty());

    Json baked = result;
    baked["output"]["material_maps"][0]["uv_map"] = "PlynthBake";
    CHECK(schemaProblemOf("blender-result.schema.json", baked).empty());
    const AssetJobOutput bakedOut = readCleanupResult(baked, "chair-00000001");
    plynth::test::requireOk(bakedOut.header.status);
    CHECK(bakedOut.materialMaps[0].uvMap == "PlynthBake");

    Json sided = result;
    sided["output"]["material_maps"][0]["two_sided"] = true;
    sided["output"]["material_maps"][0]["alpha_mode"] = "mask";
    sided["output"]["material_maps"][0]["alpha_cutoff"] = 0.3;
    CHECK(schemaProblemOf("blender-result.schema.json", sided).empty());
    const AssetJobOutput sidedOut = readCleanupResult(sided, "chair-00000001");
    plynth::test::requireOk(sidedOut.header.status);
    CHECK(sidedOut.materialMaps[0].source == SourceSurface{true, "mask", 0.3});
    CHECK(out.materialMaps[0].source == SourceSurface{});
    Json badMode = sided;
    badMode["output"]["material_maps"][0]["alpha_mode"] = "clip";
    CHECK(readCleanupResult(badMode, "chair-00000001").header.status.code == ErrorCode::BadFile);
    Json badCutoff = sided;
    badCutoff["output"]["material_maps"][0]["alpha_cutoff"] = 1.5;
    CHECK(readCleanupResult(badCutoff, "chair-00000001").header.status.code == ErrorCode::BadFile);

    CHECK(out.collisionHulls == 0);
    Json hulls = result;
    hulls["output"]["collision_hulls"] = 2;
    CHECK(schemaProblemOf("blender-result.schema.json", hulls).empty());
    const AssetJobOutput hullsOut = readCleanupResult(hulls, "chair-00000001");
    plynth::test::requireOk(hullsOut.header.status);
    CHECK(hullsOut.collisionHulls == 2);
    hulls["output"]["collision_hulls"] = 0;
    CHECK(readCleanupResult(hulls, "chair-00000001").header.status.code == ErrorCode::BadFile);

    Json nullUv = result;
    nullUv["output"]["material_maps"][0]["uv_map"] = nullptr;
    CHECK(readCleanupResult(nullUv, "chair-00000001").materialMaps[0].uvMap.empty());

    Json none = result;
    none["output"].erase("parts");
    const AssetJobOutput noParts = readCleanupResult(none, "chair-00000001");
    plynth::test::requireOk(noParts.header.status);
    CHECK(noParts.parts.empty());

    Json twice = result;
    twice["output"]["parts"].push_back(twice["output"]["parts"][0]);
    CHECK(readCleanupResult(twice, "chair-00000001").header.status.code == ErrorCode::BadFile);

    Json badName = result;
    badName["output"]["parts"][0]["name"] = "Sofa 01";
    CHECK(readCleanupResult(badName, "chair-00000001").header.status.code == ErrorCode::BadFile);

    Json badCount = result;
    badCount["output"]["parts"][0]["triangles"] = -1;
    CHECK(readCleanupResult(badCount, "chair-00000001").header.status.code == ErrorCode::BadFile);

    Json notList = result;
    notList["output"]["parts"] = "none";
    CHECK(readCleanupResult(notList, "chair-00000001").header.status.code == ErrorCode::BadFile);
}

TEST_CASE("parts and the uv map round trip through info.json and bad parts are refused", "[core][import][orient][info]") {
    plynth::test::TestLibrary lib("orient-info");
    AssetInfo info = plynth::test::makeAssetOnDisk(lib.paths, "sofa", "Sofa");
    info.parts = std::vector<AssetPart>{{"sofa_01", {"Fabric", "Wood"}, 800}, {"cushion", {"Fabric"}, 120}};
    AssetMaterial material;
    material.name = "Fabric";
    for (const MapChannel channel : {MapChannel::BaseColor, MapChannel::Normal, MapChannel::Roughness, MapChannel::Metallic}) {
        materialMap(material.maps, channel) = {"textures/maps/fabric/" + std::string(mapChannelName(channel)) + ".png", MapOrigin::Baked, "bake"};
    }
    material.previewMaps = material.maps;
    material.uvMap = "PlynthBake";
    material.source = SourceSurface{true, "mask", 0.3};
    AssetMaterial smoke = material;
    smoke.name = "Smoke";
    smoke.source = SourceSurface{false, "blend", std::nullopt};
    AssetMaterial plain = material;
    plain.name = "Plain";
    plain.source = SourceSurface{};
    info.materials = {"Fabric", "Smoke", "Plain"};
    info.materialMaps = {material, smoke, plain};
    info.collisionHulls = 2;
    const fs::path file = lib.paths.assetItems / "sofa" / "info.json";
    plynth::test::requireOk(writeAssetInfo(file, info));
    const AssetInfoRead read = readAssetInfo(file, "sofa");
    plynth::test::requireOk(read.status);
    CHECK(read.info == info);
    CHECK(read.info.materialMaps[0].uvMap == "PlynthBake");
    CHECK(plynth::test::schemaProblem("asset-info.schema.json", nlohmann::json::parse(plynth::test::readTextFile(file))).empty());
    {
        const Json written = Json::parse(plynth::test::readTextFile(file));
        CHECK(written["collision_hulls"] == 2);
        CHECK(written["material_maps"][0]["two_sided"] == true);
        CHECK(written["material_maps"][0]["alpha_mode"] == "mask");
        CHECK(written["material_maps"][0]["alpha_cutoff"] == 0.3);
        CHECK(written["material_maps"][1]["alpha_mode"] == "blend");
        CHECK_FALSE(written["material_maps"][1].contains("two_sided"));
        CHECK_FALSE(written["material_maps"][1].contains("alpha_cutoff"));
        for (const char* key : {"two_sided", "alpha_mode", "alpha_cutoff"}) CHECK_FALSE(written["material_maps"][2].contains(key));
    }

    {
        AssetInfo none = info;
        none.collisionHulls = 0;
        plynth::test::requireOk(writeAssetInfo(file, none));
        CHECK_FALSE(Json::parse(plynth::test::readTextFile(file)).contains("collision_hulls"));
        CHECK(readAssetInfo(file, "sofa").info.collisionHulls == 0);
        plynth::test::requireOk(writeAssetInfo(file, info));
    }

    Json json = Json::parse(plynth::test::readTextFile(file));
    json["parts"][1]["name"] = "sofa_01";
    writeJson(file, json);
    const AssetInfoRead dup = readAssetInfo(file, "sofa");
    CHECK(dup.status.code == ErrorCode::BadFile);
    CHECK(dup.status.where == "/parts");

    json["parts"][1]["name"] = "Bad Name";
    writeJson(file, json);
    CHECK(readAssetInfo(file, "sofa").status.code == ErrorCode::BadFile);

    json["parts"][1] = Json::object({{"name", "x"}});
    writeJson(file, json);
    CHECK(readAssetInfo(file, "sofa").status.code == ErrorCode::BadFile);
}

TEST_CASE("an info.json without parts reads, is listed for refresh and gets parts from it", "[core][import][orient][refresh]") {
    OrientFixture f("orient-old");
    f.lib.add("lamp", "Lamp", {}, {}, true);
    AssetInfoRead read = readAssetInfo(f.infoFile("lamp"), "lamp");
    plynth::test::requireOk(read.status);
    read.info.parts.reset();
    plynth::test::requireOk(writeAssetInfo(f.infoFile("lamp"), read.info));
    CHECK(plynth::test::readTextFile(f.infoFile("lamp")).find("\"parts\"") == std::string::npos);

    const AssetInfoRead again = readAssetInfo(f.infoFile("lamp"), "lamp");
    plynth::test::requireOk(again.status);
    CHECK_FALSE(again.info.parts.has_value());
    CHECK(f.lib.catalog->rescan().needsRefresh == std::vector<std::string>{"lamp"});

    plynth::test::requireOk(refreshAsset(*f.lib.catalog, f.context, "lamp").status);
    const AssetInfoRead after = readAssetInfo(f.infoFile("lamp"), "lamp");
    plynth::test::requireOk(after.status);
    REQUIRE(after.info.parts.has_value());
    CHECK(after.info.parts->size() == 1);
    CHECK(f.lib.catalog->rescan().needsRefresh.empty());
}

TEST_CASE("reorientAsset cleans the asset again with the turns and keeps its details", "[core][import][orient]") {
    OrientFixture f("orient-reorient");
    ImportRequest request = f.request("bed.obj");
    request.name = "Guest bed";
    request.tags = {"wood"};
    request.categories = {"chair"};
    request.license = "cc0";
    plynth::test::requireOk(importAsset(*f.lib.catalog, f.context, request).status);
    const fs::path folder = f.lib.paths.assetItems / "bed";
    const AssetInfoRead before = readAssetInfo(f.infoFile("bed"), "bed");
    plynth::test::requireOk(before.status);
    CHECK(before.info.size.height == 0.9);

    int blender = 0;
    const ImportOutcome outcome = reorientAsset(*f.lib.catalog, f.context, "bed", 90, 0, 0, [&](const ImportProgress& p) {
        if (p.stage == ImportStage::Blender) ++blender;
    });
    plynth::test::requireOk(outcome.status);
    CHECK(outcome.assetId == "bed");
    CHECK(blender > 0);
    CHECK(plynth::test::readTextFile(folder / "asset.blend") == "CLEANED:" + pathToUtf8(folder / "asset.blend") + ":turn=90,0,0");
    CHECK(fs::exists(folder / "asset.fbx"));
    CHECK(fs::exists(folder / "thumb.png"));

    const AssetInfoRead read = readAssetInfo(f.infoFile("bed"), "bed");
    plynth::test::requireOk(read.status);
    CHECK(read.info.name == "Guest bed");
    CHECK(read.info.tags == before.info.tags);
    CHECK(read.info.categories == before.info.categories);
    CHECK(read.info.license == "cc0");
    CHECK(read.info.source == before.info.source);
    CHECK(read.info.size.depth == 0.9);
    CHECK(read.info.size.height == 0.5);
    CHECK(read.info.parts.has_value());
    CHECK(plynth::test::schemaProblem("asset-info.schema.json", nlohmann::json::parse(plynth::test::readTextFile(f.infoFile("bed")))).empty());
    const auto record = f.lib.catalog->asset("bed");
    REQUIRE(record);
    CHECK(record->state == AssetState::Ready);
    CHECK(record->size.height == 0.5);
    CHECK(f.lib.catalog->rescan().needsRefresh.empty());
    CHECK(std::distance(fs::directory_iterator(f.lib.paths.assetStaging), fs::directory_iterator()) == 0);
}

TEST_CASE("reorientAsset refuses bad turns, no turn and an unknown asset", "[core][import][orient]") {
    OrientFixture f("orient-reorient-refuse", "hang");
    f.lib.add("lamp", "Lamp", {}, {}, true);
    const std::string info = plynth::test::readTextFile(f.infoFile("lamp"));
    CHECK(reorientAsset(*f.lib.catalog, f.context, "lamp", 45, 0, 0).status.code == ErrorCode::InvalidValue);
    CHECK(reorientAsset(*f.lib.catalog, f.context, "lamp", 0, 100, 0).status.code == ErrorCode::InvalidValue);
    CHECK(reorientAsset(*f.lib.catalog, f.context, "lamp", 0, 0, -90).status.code == ErrorCode::InvalidValue);
    CHECK(reorientAsset(*f.lib.catalog, f.context, "lamp", 0, 0, 0).status.code == ErrorCode::InvalidValue);
    CHECK(reorientAsset(*f.lib.catalog, f.context, "nothing", 90, 0, 0).status.code == ErrorCode::NotFound);
    CHECK(plynth::test::readTextFile(f.infoFile("lamp")) == info);
}

TEST_CASE("a crash while turning an asset changes nothing", "[core][import][orient]") {
    OrientFixture f("orient-crash", "crash");
    f.lib.add("lamp", "Lamp", {}, {}, true);
    const fs::path folder = f.lib.paths.assetItems / "lamp";
    const std::string info = plynth::test::readTextFile(f.infoFile("lamp"));
    const ImportOutcome outcome = reorientAsset(*f.lib.catalog, f.context, "lamp", 90, 0, 0);
    CHECK(outcome.status.code == ErrorCode::BlenderFailed);
    CHECK(plynth::test::readTextFile(f.infoFile("lamp")) == info);
    CHECK(plynth::test::readTextFile(folder / "asset.blend") == "FAKEBLEND");
}

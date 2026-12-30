#include "NativeTestScene.h"
#include "../SchemaSupport.h"

#include <plynth/core/EngineLibrary.h>
#include <plynth/core/native/LibraryGlb.h>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <fstream>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// A converter for a made up file type: it writes a one cube GLB.
class BoxConverter final : public AssetGlbConverter {
public:
    std::string_view id() const override { return "testbox"; }
    std::vector<std::string> extensions() const override { return {".testbox"}; }
    bool needsBlender() const override { return false; }
    AssetConvertOutcome convert(const AssetConvertInput& input, std::stop_token) const override
    {
        AssetConvertOutcome out;
        NativeScene scene;
        scene.building = "box";
        scene.materials = {plainMaterial("wall_mat", "wall"), plainMaterial("trim_mat", "trim")};
        NativeInstance a;
        a.mesh = addSceneMesh(scene, cubeMesh("body"));
        a.object = "body";
        a.kind = "item";
        a.group = "props";
        NativeInstance b = a;
        b.object = "lid";
        b.transform[14] = 1.0;
        scene.instances = {a, b};
        out.status = writeGlb(scene, input.outputFolder / "asset.glb");
        return out;
    }
};

const bool registered = registerAssetGlbConverter(std::make_unique<BoxConverter>());

void writeText(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary);
    out << text;
}

struct Fixture {
    explicit Fixture(const std::string& tag) : dir(tag), library(libraryPaths(dir.path() / "lib"))
    {
        fs::create_directories(library.assetStaging);
        writeText(library.assetItems / "box_one" / "source" / "box.testbox", "box one");
        writeText(library.assetItems / "box_one" / "info.json", "{}");
    }
    TempDir dir;
    LibraryPaths library;
};

}

TEST_CASE("a converter is found by its extension and an id is taken once", "[core][native][library]") {
    REQUIRE(registered);
    CHECK(findAssetGlbConverter("chair.TESTBOX") != nullptr);
    CHECK(findAssetGlbConverter("chair.unknownkind") == nullptr);
    CHECK_FALSE(registerAssetGlbConverter(std::make_unique<BoxConverter>()));
    CHECK_FALSE(registerAssetGlbConverter(nullptr));
}

TEST_CASE("an asset is converted once and then reads from its GLB", "[core][native][library]") {
    Fixture f("lib-convert");
    CHECK(assetGlbState(f.library, "box_one") == AssetGlbState::Missing);
    const AssetConvertOutcome outcome = convertAssetToGlb(f.library, "box_one", std::nullopt);
    requireOk(outcome.status);
    CHECK(assetGlbState(f.library, "box_one") == AssetGlbState::Current);
    const fs::path item = f.library.assetItems / "box_one";
    CHECK(fs::is_regular_file(item / "asset.glb"));
    CHECK(fs::is_regular_file(item / "asset-glb.json"));
    CHECK(fs::is_regular_file(item / "source" / "box.testbox"));

    const AssetGlbManifestRead manifest = readAssetGlbManifest(item);
    requireOk(manifest.status);
    CHECK(manifest.manifest == outcome.manifest);
    CHECK(manifest.manifest.converter == "testbox");
    CHECK(manifest.manifest.key.size() == 16);
    REQUIRE(manifest.manifest.meshes.size() == 2);
    CHECK(manifest.manifest.meshes[0].name == "body");
    CHECK(manifest.manifest.meshes[0].triangles == 12);
    CHECK(manifest.manifest.meshes[0].hash.size() == 40);
    CHECK(manifest.manifest.boundsMax.z == 2.0);
    const nlohmann::json json = nlohmann::json::parse(assetGlbManifestToJson(manifest.manifest).dump());
    INFO(schemaProblem("asset-glb.schema.json", json));
    CHECK(schemaProblem("asset-glb.schema.json", json).empty());

    const GlbRead read = readLibraryAsset(f.library, "box_one", {});
    requireOk(read.status);
    CHECK(read.scene.instances.size() == 2);
    LibraryAssetVariant hidden;
    hidden.hiddenParts = {"lid"};
    const GlbRead without = readLibraryAsset(f.library, "box_one", hidden);
    requireOk(without.status);
    REQUIRE(without.scene.instances.size() == 1);
    CHECK(without.scene.instances[0].object == "body");
    // The author's collision stands for the whole asset, so a version with parts left out has none of it.
    CHECK_FALSE(read.scene.meshes[0].hulls.empty());
    CHECK(without.scene.meshes[0].hulls.empty());
}

TEST_CASE("a changed source makes the conversion stale", "[core][native][library]") {
    Fixture f("lib-stale");
    requireOk(convertAssetToGlb(f.library, "box_one", std::nullopt).status);
    const fs::path source = f.library.assetItems / "box_one" / "source" / "box.testbox";
    fs::last_write_time(source, fs::file_time_type::clock::now() + std::chrono::hours(1));
    CHECK(assetGlbState(f.library, "box_one") == AssetGlbState::Stale);
    requireOk(convertAssetToGlb(f.library, "box_one", std::nullopt).status);
}

TEST_CASE("an asset that is not converted is named in the error", "[core][native][library]") {
    Fixture f("lib-missing");
    const GlbRead read = readLibraryAsset(f.library, "box_one", {});
    CHECK(read.status.code == ErrorCode::NotFound);
    CHECK(read.status.message.find("asset_not_converted") != std::string::npos);
    CHECK(convertAssetToGlb(f.library, "no_such_asset", std::nullopt).status.code == ErrorCode::NotFound);

    writeText(f.library.assetItems / "needs_blender" / "asset.blend", "blend");
    if (findAssetGlbConverter("x.blend") != nullptr) {
        CHECK(convertAssetToGlb(f.library, "needs_blender", std::nullopt).status.code == ErrorCode::BlenderNotFound);
    }
}

TEST_CASE("the whole library converts once and leaves current assets alone", "[core][native][library]") {
    Fixture f("lib-all");
    writeText(f.library.assetItems / "box_two" / "box.testbox", "box two");
    int last = 0;
    const LibraryConvertOutcome first = convertLibraryToGlb(f.library, std::nullopt, [&](int done, int) { last = done; });
    requireOk(first.status);
    CHECK(first.converted == 2);
    CHECK(first.failed.empty());
    CHECK(last == 2);
    const LibraryConvertOutcome second = convertLibraryToGlb(f.library, std::nullopt);
    CHECK(second.converted == 0);
    CHECK(second.current == 2);
}

TEST_CASE("the content key of a converted asset follows asset.glb and textures", "[core][native][library]") {
    Fixture f("lib-key");
    const ExportShaping shaping;
    const ExportBudget budget;
    requireOk(convertAssetToGlb(f.library, "box_one", std::nullopt).status);
    const LibraryKey before = libraryContentKey(f.library, LibraryEntryKind::Asset, "box_one", {}, shaping, budget);
    requireOk(before.status);
    const fs::path glb = f.library.assetItems / "box_one" / "asset.glb";
    std::ofstream(glb, std::ios::binary | std::ios::app) << "extra bytes";
    const LibraryKey after = libraryContentKey(f.library, LibraryEntryKind::Asset, "box_one", {}, shaping, budget);
    requireOk(after.status);
    CHECK(before.key != after.key);
    CHECK(kLibraryExportVersion == 4);
}

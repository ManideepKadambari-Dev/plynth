#include "NativeTestScene.h"
#include "../CatalogSupport.h"
#include "../SchemaSupport.h"

#include <plynth/core/EngineLibrary.h>
#include <plynth/core/native/LibraryGlb.h>
#include <plynth/core/native/MixedGlow.h>

#include <catch2/catch_test_macros.hpp>

#include <opencv2/imgcodecs.hpp>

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

TEST_CASE("few enough assets are in Blender at once for the PC's memory", "[core][native][library]") {
    constexpr long long kGigabyte = 1024LL * 1024 * 1024;
    CHECK(blenderConversionsAtOnce(0, 32) == 1);
    CHECK(blenderConversionsAtOnce(3 * kGigabyte, 32) == 1);
    CHECK(blenderConversionsAtOnce(20 * kGigabyte, 32) == 5);
    CHECK(blenderConversionsAtOnce(100 * kGigabyte, 32) == 6);
    CHECK(blenderConversionsAtOnce(100 * kGigabyte, 8) == 2);
    CHECK(blenderConversionsAtOnce(100 * kGigabyte, 2) == 1);
}

TEST_CASE("an asset with large maps counts for more of the PC's memory", "[core][native][library]") {
    constexpr long long kGigabyte = 1024LL * 1024 * 1024;
    Fixture f("lib-need");
    const fs::path item = f.library.assetItems / "box_one";
    CHECK(blenderConversionMemory(item) == 4 * kGigabyte);
    const auto picture = [&](const std::string& name, const cv::Mat& pixels) {
        const fs::path file = item / "textures" / "maps" / "wood" / name;
        fs::create_directories(file.parent_path());
        std::vector<unsigned char> bytes;
        REQUIRE(cv::imencode(file.extension().string(), pixels, bytes));
        std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    };
    picture("base_color.png", cv::Mat(20, 30, CV_8UC3, cv::Scalar(1, 2, 3)));
    CHECK(blenderConversionMemory(item) == 4 * kGigabyte + 600 * 10);
    picture("roughness.jpg", cv::Mat(10, 40, CV_8UC1, cv::Scalar(9)));
    CHECK(blenderConversionMemory(item) == 4 * kGigabyte + 1000 * 10);
    picture("normal.png", cv::Mat(10, 10, CV_16UC3, cv::Scalar(1, 2, 3)));
    CHECK(blenderConversionMemory(item) == 4 * kGigabyte + 1000 * 10 + 100 * 20);
    writeText(item / "textures" / "preview" / "small.png", "not a picture");
    writeText(item / "textures" / "maps" / "notes.txt", "not a picture");
    CHECK(blenderConversionMemory(item) == 4 * kGigabyte + 1000 * 10 + 100 * 20);
}

TEST_CASE("a conversion starts only when it fits beside the running ones, and a huge one runs alone", "[core][native][library]") {
    CHECK_FALSE(nextBlenderConversion({}, 0, 0, 20).has_value());
    CHECK(nextBlenderConversion({17, 4}, 0, 0, 20) == 0);
    CHECK(nextBlenderConversion({4, 4}, 17, 1, 20) == std::nullopt);
    CHECK(nextBlenderConversion({17, 4}, 4, 1, 20) == 1);
    CHECK(nextBlenderConversion({4}, 16, 4, 20) == 0);
    CHECK(nextBlenderConversion({40}, 0, 0, 20) == 0);
    CHECK(nextBlenderConversion({40}, 4, 1, 20) == std::nullopt);
}

TEST_CASE("several assets convert side by side and each outcome belongs to its id", "[core][native][library]") {
    Fixture f("lib-several");
    std::vector<std::string> ids{"box_one"};
    for (int i = 0; i < 12; ++i) {
        const std::string id = "box_more_" + std::to_string(i);
        writeText(f.library.assetItems / id / "source" / "box.testbox", id);
        writeText(f.library.assetItems / id / "info.json", "{}");
        ids.push_back(id);
    }
    ids.insert(ids.begin() + 3, "not_there");
    std::vector<int> seen;
    int lastTotal = 0;
    const std::vector<AssetConvertOutcome> made = convertAssetsToGlb(f.library, ids, std::nullopt, [&](int done, int total) {
        seen.push_back(done);
        lastTotal = total;
    });
    REQUIRE(made.size() == ids.size());
    for (std::size_t i = 0; i < ids.size(); ++i) {
        INFO(ids[i]);
        CHECK(made[i].status.ok() == (ids[i] != "not_there"));
        if (made[i].status.ok()) CHECK(assetGlbState(f.library, ids[i]) == AssetGlbState::Current);
    }
    CHECK(lastTotal == 14);
    REQUIRE(seen.size() == 14);
    for (std::size_t i = 0; i < seen.size(); ++i) CHECK(seen[i] == static_cast<int>(i) + 1);

    std::stop_source stopped;
    stopped.request_stop();
    CHECK(convertAssetsToGlb(f.library, {"box_one"}, std::nullopt, {}, stopped.get_token())[0].status.code == ErrorCode::Cancelled);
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

TEST_CASE("only a flat grey glow that the import baked at strength 1 is dropped", "[core][native][library][glow]") {
    TestLibrary lib("lib-glow");
    lib.add("plant", "Plant");
    const fs::path item = lib.paths.assetItems / "plant";
    const fs::path file = item / "info.json";
    const std::string picture = "textures/maps/leaf/emission.png";
    // Runs the rule on one material and says whether it still glows.
    const auto glows = [&](const cv::Scalar& bgr, float strength, MapOrigin origin, bool trueGlow = false) {
        std::vector<unsigned char> png;
        REQUIRE(cv::imencode(".png", cv::Mat(16, 16, CV_8UC3, bgr), png));
        writeText(item / picture, std::string(png.begin(), png.end()));
        AssetInfoRead read = readAssetInfo(file, "plant");
        requireOk(read.status);
        AssetMaterial leaf;
        leaf.name = "Leaf";
        for (const MapChannel channel : {MapChannel::BaseColor, MapChannel::Normal, MapChannel::Roughness, MapChannel::Metallic}) {
            materialMap(leaf.maps, channel) = {"textures/maps/leaf/" + std::string(mapChannelName(channel)) + ".png", MapOrigin::File, "leaf.png"};
            materialMap(leaf.previewMaps, channel) = materialMap(leaf.maps, channel);
        }
        materialMap(leaf.maps, MapChannel::Emission) = {picture, origin, "Eevee, 2048 px"};
        materialMap(leaf.previewMaps, MapChannel::Emission) = materialMap(leaf.maps, MapChannel::Emission);
        leaf.maps.surface.emissionStrength = strength;
        read.info.materials = {"Leaf"};
        read.info.trueGlow = trueGlow;
        read.info.materialMaps = {leaf};
        requireOk(writeAssetInfo(file, read.info));
        NativeScene scene;
        scene.materials = {plainMaterial("leaf", "")};
        scene.materials[0].emission = {1.0f, 1.0f, 1.0f};
        scene.materials[0].emissionStrength = strength;
        LibraryTexture glow;
        glow.file = item / picture;
        glow.role = "emission";
        scene.materials[0].textures.push_back(glow);
        dropMixedGlow(item, scene);
        const bool still = scene.materials[0].emissionStrength > 0.0f;
        CHECK(scene.materials[0].textures.size() == (still ? 1u : 0u));
        return still;
    };
    CHECK_FALSE(glows({188, 188, 188}, 1.0f, MapOrigin::Baked));
    CHECK(glows({188, 188, 188}, 1.0f, MapOrigin::Baked, true));
    CHECK(glows({188, 188, 188}, 2.0f, MapOrigin::Baked));
    CHECK(glows({188, 188, 188}, 1.0f, MapOrigin::File));
    CHECK(glows({142, 237, 255}, 1.0f, MapOrigin::Baked));
    CHECK(glows({255, 255, 255}, 1.0f, MapOrigin::Baked));
}

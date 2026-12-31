#include "NativeTestScene.h"
#include "../SchemaSupport.h"
#include "native/LighterGlb.h"

#include <plynth/core/EngineLibrary.h>
#include <plynth/core/native/AssetOptimize.h>
#include <plynth/core/native/LibraryGlb.h>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <memory>
#include <set>
#include <stop_token>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

constexpr int kSteps = 80;

// A finely divided part of a cylinder in two materials, with two UV sets, tangents, a colour layer and a hull.
NativeMesh panelMesh()
{
    NativeMesh mesh;
    mesh.name = "panel";
    mesh.uvs.resize(2);
    for (int j = 0; j <= kSteps; ++j) {
        for (int i = 0; i <= kSteps; ++i) {
            const float angle = static_cast<float>(i) / kSteps;
            const float height = static_cast<float>(j) / kSteps;
            const float s = std::sin(angle);
            const float c = std::cos(angle);
            mesh.positions.push_back({s, -c, height});
            mesh.normals.push_back({s, -c, 0.0f});
            mesh.tangents.push_back({c, s, 0.0f, 1.0f});
            mesh.uvs[0].push_back({angle, height});
            mesh.uvs[1].push_back({0.1f + 0.5f * angle, 0.1f + 0.5f * height});
            mesh.weathering.push_back({angle, height, 0.0f, 1.0f});
        }
    }
    const auto addHalf = [&](int from, int to, const std::string& slot) {
        const std::uint32_t first = static_cast<std::uint32_t>(mesh.indices.size());
        for (int j = from; j < to; ++j) {
            for (int i = 0; i < kSteps; ++i) {
                const std::uint32_t a = static_cast<std::uint32_t>(j * (kSteps + 1) + i);
                const std::uint32_t up = a + kSteps + 1;
                for (const std::uint32_t index : {a, a + 1, up + 1, a, up + 1, up}) mesh.indices.push_back(index);
            }
        }
        mesh.submeshes.push_back({first, static_cast<std::uint32_t>(mesh.indices.size()) - first, slot});
    };
    addHalf(0, kSteps / 2, "wall");
    addHalf(kSteps / 2, kSteps, "trim");
    mesh.collision = AssemblyCollision::Convex;
    mesh.hulls.push_back({Float3{0, -1, 0}, Float3{0.8f, -0.5f, 0}, Float3{0, -1, 1}, Float3{0.8f, -0.5f, 1}});
    setMeshHash(mesh);
    return mesh;
}

// A converter for a made up file type: it writes the panel with a texture and a small cube.
class PanelConverter final : public AssetGlbConverter {
public:
    std::string_view id() const override { return "testpanel"; }
    std::vector<std::string> extensions() const override { return {".testpanel"}; }
    bool needsBlender() const override { return false; }
    AssetConvertOutcome convert(const AssetConvertInput& input, std::stop_token) const override
    {
        AssetConvertOutcome out;
        const fs::path picture = input.outputFolder / "textures" / "wood grain.png";
        fs::create_directories(picture.parent_path());
        std::ofstream(picture, std::ios::binary) << "not really a picture";
        NativeScene scene;
        scene.building = "panel";
        scene.materials = {plainMaterial("wall_mat", "wall"), plainMaterial("trim_mat", "trim")};
        LibraryTexture texture;
        texture.hash = "0123456789abcdef";
        texture.file = picture;
        texture.role = "base_color";
        texture.colourSpace = "srgb";
        scene.materials[0].textures.push_back(texture);
        NativeInstance panel;
        panel.mesh = addSceneMesh(scene, panelMesh());
        panel.object = "panel_front";
        panel.kind = "item";
        panel.group = "props";
        NativeInstance cube = panel;
        cube.mesh = addSceneMesh(scene, cubeMesh("knob", 0.1f));
        cube.object = "knob";
        scene.instances = {panel, cube};
        GlbWriteOptions options;
        options.embedTextures = false;
        out.status = writeGlb(scene, input.outputFolder / "asset.glb", options);
        return out;
    }
};

const bool registered = registerAssetGlbConverter(std::make_unique<PanelConverter>());

void writeText(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}

struct Fixture {
    explicit Fixture(const std::string& tag) : dir(tag), root(dir.path() / "lib"), library(libraryPaths(root)), item(library.assetItems / "panel")
    {
        fs::create_directories(library.assetStaging);
        writeText(item / "source" / "panel.testpanel", "panel");
        writeText(item / "info.json", "{}");
        requireOk(convertAssetToGlb(library, "panel", std::nullopt).status);
    }

    std::string key() const
    {
        const LibraryKey made = libraryContentKey(library, LibraryEntryKind::Asset, "panel", {}, {}, {});
        requireOk(made.status);
        return made.key;
    }

    std::set<std::string> files() const
    {
        std::set<std::string> names;
        for (const auto& entry : fs::directory_iterator(item)) names.insert(entry.path().filename().string());
        return names;
    }

    TempDir dir;
    fs::path root;
    LibraryPaths library;
    fs::path item;
};

// The JSON part of a GLB file.
nlohmann::json jsonOf(const fs::path& glb)
{
    const std::string bytes = readTextFile(glb);
    std::uint32_t length = 0;
    REQUIRE(bytes.size() > 20);
    std::memcpy(&length, bytes.data() + 12, 4);
    return nlohmann::json::parse(bytes.substr(20, length));
}

// Everything one point carries, as bytes.
std::string pointBytes(const NativeMesh& mesh, std::size_t i)
{
    std::string out;
    const auto add = [&](const auto& value) { out.append(reinterpret_cast<const char*>(&value), sizeof value); };
    add(mesh.positions[i]);
    add(mesh.normals[i]);
    add(mesh.tangents[i]);
    add(mesh.weathering[i]);
    for (const auto& set : mesh.uvs) add(set[i]);
    return out;
}

}

TEST_CASE("a lighter copy has far fewer triangles and keeps everything else", "[core][native][lighter]") {
    REQUIRE(registered);
    const Fixture f("lighter-make");
    CHECK(lighterInfo(f.root, "panel").state == LighterState::None);
    const std::string original = readTextFile(f.item / "asset.glb");
    const LighterInfo made = makeLighterCopy(f.root, "panel", {});
    requireOk(made.status);
    CHECK(made.state == LighterState::Made);
    CHECK(made.settings == LighterSettings{});
    CHECK(made.originalTriangles == 2 * kSteps * kSteps + 12);
    CHECK(made.lighterTriangles < made.originalTriangles / 3);
    CHECK(made.lighterBytes < made.originalBytes);
    CHECK(made.worstDistanceMm <= 0.1502);
    CHECK_FALSE(made.heavy);
    CHECK(readTextFile(f.item / "asset.glb") == original);

    const nlohmann::json record = nlohmann::json::parse(readTextFile(f.item / kLighterInfoFileName));
    INFO(schemaProblem("asset-light.schema.json", record));
    CHECK(schemaProblem("asset-light.schema.json", record).empty());

    const GlbRead before = readGlb(f.item / "asset.glb");
    const GlbRead after = readGlb(f.item / kLighterGlbFileName);
    requireOk(before.status);
    requireOk(after.status);
    CHECK(after.scene.materials == before.scene.materials);
    REQUIRE(after.scene.instances.size() == 2);
    CHECK(after.scene.instances[0].object == "panel_front");
    CHECK(after.scene.instances[1].object == "knob");
    const NativeMesh& old = before.scene.meshes[before.scene.instances[0].mesh];
    const NativeMesh& light = after.scene.meshes[after.scene.instances[0].mesh];
    CHECK(light.hash != old.hash);
    CHECK(light.name == old.name);
    CHECK(light.hulls == old.hulls);
    CHECK(light.collision == old.collision);
    REQUIRE(light.submeshes.size() == 2);
    CHECK(light.submeshes[0].slot == "wall");
    CHECK(light.submeshes[1].slot == "trim");
    // The small part is as it was.
    CHECK(after.scene.meshes[after.scene.instances[1].mesh] == before.scene.meshes[before.scene.instances[1].mesh]);

    REQUIRE(light.uvs.size() == 2);
    REQUIRE(light.tangents.size() == light.positions.size());
    REQUIRE(light.weathering.size() == light.positions.size());
    std::set<std::string> points;
    for (std::size_t i = 0; i < old.positions.size(); ++i) points.insert(pointBytes(old, i));
    std::size_t strangers = 0;
    for (std::size_t i = 0; i < light.positions.size(); ++i) strangers += points.count(pointBytes(light, i)) == 0 ? 1 : 0;
    CHECK(strangers == 0);

    const nlohmann::json oldJson = jsonOf(f.item / "asset.glb");
    const nlohmann::json newJson = jsonOf(f.item / kLighterGlbFileName);
    for (const char* part : {"nodes", "scenes", "materials", "images", "textures"}) {
        INFO(part);
        REQUIRE(oldJson.contains(part));
        CHECK(newJson.at(part) == oldJson.at(part));
    }
}

TEST_CASE("accepting the copy and going back change what is read and the content key", "[core][native][lighter]") {
    const Fixture f("lighter-accept");
    const std::string before = f.key();
    CHECK(acceptLighterCopy(f.root, "panel").code == ErrorCode::NotFound);
    requireOk(useOriginalAsset(f.root, "panel"));
    const LighterInfo made = makeLighterCopy(f.root, "panel", {});
    requireOk(made.status);
    CHECK((assetGlbInUse(f.item) == f.item / "asset.glb"));
    CHECK(f.key() == before);
    CHECK(lighter::hashInUse(f.item).empty());
    const auto trianglesRead = [&] {
        const GlbRead read = readLibraryAsset(f.library, "panel", {});
        requireOk(read.status);
        long long total = 0;
        for (const NativeInstance& instance : read.scene.instances) total += meshTriangles(read.scene.meshes[instance.mesh]);
        return total;
    };
    CHECK(trianglesRead() == made.originalTriangles);

    requireOk(acceptLighterCopy(f.root, "panel"));
    requireOk(acceptLighterCopy(f.root, "panel"));
    CHECK(lighterInfo(f.root, "panel").state == LighterState::Accepted);
    CHECK((assetGlbInUse(f.item) == f.item / kLighterGlbFileName));
    CHECK(assetGlbState(f.library, "panel") == AssetGlbState::Current);
    CHECK(lighter::hashInUse(f.item).size() == 16);
    CHECK(f.key() != before);
    CHECK(trianglesRead() == made.lighterTriangles);

    requireOk(useOriginalAsset(f.root, "panel"));
    CHECK(lighterInfo(f.root, "panel").state == LighterState::Made);
    CHECK(f.key() == before);
    CHECK(trianglesRead() == made.originalTriangles);

    // Making it again takes an accepted copy out of use.
    requireOk(acceptLighterCopy(f.root, "panel"));
    LighterSettings coarse;
    coarse.distanceMm = 1.0;
    coarse.normalDegrees = 10.0;
    const LighterInfo again = makeLighterCopy(f.root, "panel", coarse);
    requireOk(again.status);
    CHECK(again.state == LighterState::Made);
    CHECK(again.settings == coarse);
    CHECK(again.lighterTriangles < made.lighterTriangles);
    CHECK(f.key() == before);

    requireOk(useOriginalAsset(f.root, "panel", true));
    CHECK(lighterInfo(f.root, "panel").state == LighterState::None);
    CHECK_FALSE(fs::exists(f.item / kLighterGlbFileName));
    CHECK_FALSE(fs::exists(f.item / kLighterInfoFileName));
}

TEST_CASE("a cancelled run leaves the asset as it was", "[core][native][lighter]") {
    const Fixture f("lighter-cancel");
    const std::set<std::string> before = f.files();
    std::stop_source stop;
    const auto stopSoon = [&](double part) {
        if (part > 0.1) stop.request_stop();
    };
    CHECK(makeLighterCopy(f.root, "panel", {}, stopSoon, stop.get_token()).status.code == ErrorCode::Cancelled);
    CHECK(f.files() == before);

    // An accepted copy stays accepted when making another one is cancelled.
    requireOk(makeLighterCopy(f.root, "panel", {}).status);
    requireOk(acceptLighterCopy(f.root, "panel"));
    const std::string key = f.key();
    std::stop_source second;
    second.request_stop();
    const LighterInfo cancelled = makeLighterCopy(f.root, "panel", {}, {}, second.get_token());
    CHECK(cancelled.status.code == ErrorCode::Cancelled);
    CHECK(cancelled.state == LighterState::Accepted);
    CHECK(f.key() == key);
}

TEST_CASE("a copy of an asset that changed since is not used", "[core][native][lighter]") {
    const Fixture f("lighter-stale");
    requireOk(makeLighterCopy(f.root, "panel", {}).status);
    requireOk(acceptLighterCopy(f.root, "panel"));

    // A new write time alone, as after copying a library, changes nothing.
    fs::last_write_time(f.item / "asset.glb", fs::file_time_type::clock::now() + std::chrono::hours(1));
    CHECK(lighterInfo(f.root, "panel").state == LighterState::Accepted);

    std::ofstream(f.item / "asset.glb", std::ios::binary | std::ios::app) << "more";
    CHECK(lighterInfo(f.root, "panel").state == LighterState::Stale);
    CHECK((assetGlbInUse(f.item) == f.item / "asset.glb"));
    CHECK(lighter::hashInUse(f.item).empty());
    CHECK(acceptLighterCopy(f.root, "panel").code == ErrorCode::InvalidValue);
}

TEST_CASE("a copy that is not the file its record describes is not used", "[core][native][lighter]") {
    const Fixture f("lighter-broken");
    requireOk(makeLighterCopy(f.root, "panel", {}).status);
    requireOk(acceptLighterCopy(f.root, "panel"));
    writeText(f.item / kLighterGlbFileName, "short");
    CHECK((assetGlbInUse(f.item) == f.item / "asset.glb"));
    CHECK(lighterInfo(f.root, "panel").state == LighterState::None);
    writeText(f.item / kLighterInfoFileName, "{ not json");
    CHECK((assetGlbInUse(f.item) == f.item / "asset.glb"));
}

TEST_CASE("the lighter copy is never taken as the file an asset is converted from", "[core][native][lighter]") {
    const Fixture f("lighter-source");
    requireOk(makeLighterCopy(f.root, "panel", {}).status);
    fs::remove_all(f.item / "source");
    CHECK(convertAssetToGlb(f.library, "panel", std::nullopt).status.code == ErrorCode::NotFound);
}

TEST_CASE("bad settings, ids and assets are refused", "[core][native][lighter]") {
    const Fixture f("lighter-refuse");
    LighterSettings bad;
    bad.distanceMm = 0.01;
    CHECK(makeLighterCopy(f.root, "panel", bad).status.code == ErrorCode::InvalidValue);
    bad.distanceMm = std::nan("");
    CHECK(makeLighterCopy(f.root, "panel", bad).status.code == ErrorCode::InvalidValue);
    bad = {};
    bad.normalDegrees = 0.0;
    CHECK(makeLighterCopy(f.root, "panel", bad).status.code == ErrorCode::InvalidValue);
    bad = {};
    bad.uvShiftMm = 100.0;
    CHECK(makeLighterCopy(f.root, "panel", bad).status.code == ErrorCode::InvalidValue);
    CHECK(lighterInfo(f.root, "nothing_here").status.code == ErrorCode::NotFound);
    CHECK_FALSE(lighterInfo(f.root, "../panel").status.ok());
    writeText(f.library.assetItems / "raw" / "info.json", "{}");
    CHECK(makeLighterCopy(f.root, "raw", {}).status.code == ErrorCode::NotFound);
}

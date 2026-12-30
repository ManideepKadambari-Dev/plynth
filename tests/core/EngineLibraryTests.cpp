#include "FakeBlender.h"
#include "TestSupport.h"

#include <plynth/core/EditSession.h>
#include <plynth/core/EngineLibrary.h>
#include <plynth/core/EngineLink.h>
#include <plynth/core/EngineLibrarySend.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/catalog/MaterialInfo.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// Writes a text file, making its folder.
void writeText(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}

// A library folder with one asset, chair_oak, and one material, oak_planks, holding small stand in files.
struct Fixture {
    explicit Fixture(const std::string& tag) : dir(tag), library(libraryPaths(dir.path() / "lib"))
    {
        writeText(library.assetItems / "chair_oak" / "asset.blend", "blend one");
        writeText(library.assetItems / "chair_oak" / "info.json", "{}");
        writeText(library.assetItems / "chair_oak" / "textures" / "maps" / "base_color.png", "map one");
        writeText(library.materialItems / "oak_planks" / "info.json", "{}");
        writeText(library.materialItems / "oak_planks" / "textures" / "base_color.jpg", "oak one");
    }

    // The key of the asset with a variant, the unreal shaping and the default budget.
    std::string assetKey(const LibraryAssetVariant& variant = {}, const ExportBudget& budget = {}) const
    {
        ExportShaping shaping;
        shaping.packOrm = true;
        const LibraryKey key = libraryContentKey(library, LibraryEntryKind::Asset, "chair_oak", variant, shaping, budget);
        REQUIRE(key.status.ok());
        return key.key;
    }

    TempDir dir;
    LibraryPaths library;
};

// Makes a complete cached export folder of the asset for a key, as a finished run leaves it.
fs::path makeCached(const Fixture& f, const std::string& key)
{
    const fs::path folder = f.library.root / "cache" / "unreal" / "assets" / "chair_oak" / key;
    writeText(folder / "SM_ChairOak.fbx", "fbx");
    writeText(folder / "ChairOak_materials.json", "{}");
    nlohmann::json done = {{"format", "plynth-library-export"}, {"version", kLibraryExportVersion}, {"kind", "asset"},
                           {"id", "chair_oak"}, {"key", key}, {"variant", ""}, {"mesh_file", "SM_ChairOak.fbx"},
                           {"materials_file", "ChairOak_materials.json"},
                           {"meshes", nlohmann::json::array({{{"name", "SM_ChairOak"}, {"translucent", false}, {"triangles", 120}}})},
                           {"hidden_parts", nlohmann::json::array()}, {"materials", nlohmann::json::array()}};
    writeText(folder / "export.json", done.dump());
    return folder;
}


}

TEST_CASE("the same files give the same key", "[core][enginelibrary]")
{
    Fixture f("lib-key-same");
    CHECK(f.assetKey() == f.assetKey());
    CHECK(f.assetKey().size() == 16);
    Fixture other("lib-key-other");
    CHECK(other.assetKey() == f.assetKey());
}

TEST_CASE("a changed map file changes the key", "[core][enginelibrary]")
{
    Fixture f("lib-key-map");
    const std::string before = f.assetKey();
    writeText(f.library.assetItems / "chair_oak" / "textures" / "maps" / "base_color.png", "map two, longer");
    CHECK(f.assetKey() != before);
}

TEST_CASE("a changed blend file and a changed material file change the key", "[core][enginelibrary]")
{
    Fixture f("lib-key-blend");
    const std::string before = f.assetKey();
    writeText(f.library.assetItems / "chair_oak" / "asset.blend", "blend two, longer");
    CHECK(f.assetKey() != before);
    const LibraryKey one = libraryContentKey(f.library, LibraryEntryKind::Material, "oak_planks", {}, {}, {});
    writeText(f.library.materialItems / "oak_planks" / "textures" / "base_color.jpg", "oak two, longer");
    const LibraryKey two = libraryContentKey(f.library, LibraryEntryKind::Material, "oak_planks", {}, {}, {});
    REQUIRE(one.status.ok());
    REQUIRE(two.status.ok());
    CHECK(one.key != two.key);
}

TEST_CASE("a variant changes the key, and so does the file of its material", "[core][enginelibrary]")
{
    Fixture f("lib-key-variant");
    LibraryAssetVariant hidden;
    hidden.hiddenParts = {"cushion"};
    LibraryAssetVariant painted;
    painted.materials = {{"Fabric", "oak_planks"}};
    const std::string plain = f.assetKey();
    CHECK(f.assetKey(hidden) != plain);
    CHECK(f.assetKey(painted) != plain);
    CHECK(f.assetKey(hidden) != f.assetKey(painted));
    const std::string before = f.assetKey(painted);
    writeText(f.library.materialItems / "oak_planks" / "textures" / "base_color.jpg", "oak two, longer");
    CHECK(f.assetKey(painted) != before);
    CHECK(f.assetKey() == plain);
}

TEST_CASE("the texture caps change the key", "[core][enginelibrary]")
{
    Fixture f("lib-key-budget");
    ExportBudget capped;
    capped.textureSize = 2048;
    CHECK(f.assetKey({}, capped) != f.assetKey());
}

TEST_CASE("an unknown library item has no key", "[core][enginelibrary]")
{
    Fixture f("lib-key-unknown");
    const LibraryKey key = libraryContentKey(f.library, LibraryEntryKind::Asset, "nothing_here", {}, {}, {});
    CHECK(key.status.code == ErrorCode::NotFound);
}

TEST_CASE("file hashes are kept in the cache folder", "[core][enginelibrary]")
{
    Fixture f("lib-key-file");
    f.assetKey();
    CHECK(fs::is_regular_file(f.library.root / "cache" / "keys.json"));
}










namespace {

// Writes a valid library material with the four pictures every material needs into the fixture's library.
void writeLibraryMaterial(const Fixture& f, const std::string& id)
{
    const fs::path folder = f.library.materialItems / id;
    for (const char* map : {"base_color", "normal", "roughness", "metallic"})
        writeText(folder / "textures" / (std::string(map) + ".png"), std::string(map) + " picture of " + id);
    MaterialInfo info;
    info.id = id;
    info.name = id;
    info.groups = {"wall"};
    info.tags = {"test"};
    info.materialClass = MaterialClass::Brick;
    info.license = "own_work";
    info.source = {"texture_set", id, *parseSessionTime("2026-12-08T10:00:00Z")};
    info.tileSize = {1.0, 1.0};
    info.textureSize = {4, 4};
    info.maps.baseColor = {"textures/base_color.png", MapOrigin::File, "base.png"};
    info.maps.normal = {"textures/normal.png", MapOrigin::File, "normal.png"};
    info.maps.roughness = {"textures/roughness.png", MapOrigin::File, "roughness.png"};
    info.maps.metallic = {"textures/metallic.png", MapOrigin::File, "metallic.png"};
    requireOk(writeMaterialInfo(folder / "info.json", info));
}


// The tasks of the jobs the fake Blender ran, in order.
std::vector<std::string> fakeTasks(const Fixture& f)
{
    std::vector<std::string> out;
    std::ifstream in(f.dir.path() / "blender" / "fake_jobs.log");
    for (std::string line; std::getline(in, line);) {
        const nlohmann::json job = nlohmann::json::parse(line, nullptr, false);
        if (job.is_object() && job.contains("task")) out.push_back(job["task"].get<std::string>());
    }
    return out;
}

// The names in a folder and below it that start with the temporary prefix.
std::vector<std::string> makingFolders(const fs::path& root)
{
    std::vector<std::string> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = pathToUtf8(it->path().filename());
        if (name.rfind(".making-", 0) == 0) out.push_back(name);
    }
    return out;
}

}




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

LibraryExportRequest requestFor(const Fixture& f)
{
    LibraryExportRequest request;
    request.library = f.library;
    request.link = "unreal";
    request.shaping.packOrm = true;
    request.wanted.push_back(LibraryWanted{LibraryEntryKind::Asset, "chair_oak", {}});
    return request;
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

TEST_CASE("a complete cache folder is reused and nothing is made", "[core][enginelibrary]")
{
    Fixture f("lib-reuse");
    makeCached(f, f.assetKey());
    const LibraryExportOutcome out = prepareLibraryExports(requestFor(f));
    REQUIRE(out.status.ok());
    CHECK(out.reused == 1);
    CHECK(out.made == 0);
    REQUIRE(out.exports.size() == 1);
    CHECK(out.exports[0].meshes == std::vector<std::string>{"SM_ChairOak"});
    CHECK(out.exports[0].triangles == std::vector<long long>{120});
    CHECK(out.exports[0].meshFile == "SM_ChairOak.fbx");
}

TEST_CASE("a cache folder without its done marker is made again", "[core][enginelibrary]")
{
    Fixture f("lib-broken");
    const fs::path folder = makeCached(f, f.assetKey());
    fs::remove(folder / "export.json");
    const LibraryExportOutcome out = prepareLibraryExports(requestFor(f));
    CHECK(out.reused == 0);
    CHECK_FALSE(out.status.ok());
}

TEST_CASE("without reuse every export is made again", "[core][enginelibrary]")
{
    Fixture f("lib-noreuse");
    makeCached(f, f.assetKey());
    LibraryExportRequest request = requestFor(f);
    request.reuse = false;
    const LibraryExportOutcome out = prepareLibraryExports(request);
    CHECK(out.reused == 0);
}

TEST_CASE("the library items a building uses are found in its files", "[core][enginelibrary]")
{
    Fixture f("lib-wanted");
    writeText(f.dir.path() / "House_materials.json",
              R"({"materials": [{"key": "OakPlanks", "material": "oak_planks"}, {"key": "Neutral_Glass", "material": null},
                                {"key": "Gone", "material": "not_in_library"}, {"key": "Again", "material": "oak_planks"}]})");
    writeText(f.dir.path() / "export_report.json",
              R"({"parts": {"file": "House_parts.json", "placements": 3, "assets": [
                   {"asset": "chair_oak", "variant": "", "hidden_parts": [], "materials": {}},
                   {"asset": "chair_oak", "variant": "x", "hidden_parts": ["cushion"], "materials": {"Fabric": "oak_planks"}},
                   {"asset": "chair_oak", "variant": "", "hidden_parts": [], "materials": {}}]}})");
    const auto wanted = libraryWantedFromFiles(f.library, f.dir.path() / "House_materials.json", f.dir.path() / "export_report.json");
    REQUIRE(wanted.size() == 3);
    CHECK(wanted[0].kind == LibraryEntryKind::Asset);
    CHECK(wanted[0].variant.hiddenParts.empty());
    CHECK(wanted[1].variant.hiddenParts == std::vector<std::string>{"cushion"});
    CHECK(wanted[2].kind == LibraryEntryKind::Material);
    CHECK(wanted[2].id == "oak_planks");
}

TEST_CASE("the manifest lists each texture of the building once by content", "[core][enginelibrary]")
{
    Fixture f("lib-manifest");
    const fs::path out = f.dir.path() / "out";
    const std::string png("\x89PNG\r\n\x1a\n\0\0\0\rIHDR\0\0\x08\0\0\0\0\x04\x10", 25);
    writeText(out / "Textures" / "T_Oak_BaseColor.png", png);
    writeText(out / "Textures" / "T_Pine_BaseColor.png", png);
    writeText(out / "House_materials.json",
              R"({"materials": [{"key": "Oak", "material": null, "textures": {"base_color": "Textures/T_Oak_BaseColor.png", "orm": null}},
                                {"key": "Pine", "material": null, "textures": {"base_color": "Textures/T_Pine_BaseColor.png"}}]})");
    LibrarySendRequest request;
    request.exports = requestFor(f);
    request.exports.wanted.clear();
    request.sourceFolder = out;
    request.materialsFile = out / "House_materials.json";
    request.stem = "House";
    const LibrarySendOutcome sent = sendLibrary(request);
    REQUIRE(sent.status.ok());
    CHECK(sent.manifestName == "House_library.json");
    REQUIRE(sent.textures.size() == 2);
    CHECK(sent.textures[0].hash == sent.textures[1].hash);
    CHECK(sent.textures[0].hash.size() == 16);
    CHECK(sent.textures[0].width == 2048);
    CHECK(sent.textures[0].height == 4);
    CHECK(sent.textures[0].colourSpace == "srgb");
    std::ifstream in(out / "House_library.json");
    const nlohmann::json manifest = nlohmann::json::parse(in);
    CHECK(manifest["textures"].size() == 2);
    std::ifstream materialsIn(out / "House_materials.json");
    const nlohmann::json materials = nlohmann::json::parse(materialsIn);
    CHECK(materials["materials"][0]["texture_hashes"]["base_color"] == sent.textures[0].hash);
}

TEST_CASE("a building with no library items and no textures gets no manifest", "[core][enginelibrary]")
{
    Fixture f("lib-nothing");
    LibrarySendRequest request;
    request.exports = requestFor(f);
    request.exports.wanted.clear();
    request.sourceFolder = f.dir.path();
    request.stem = "House";
    const LibrarySendOutcome sent = sendLibrary(request);
    CHECK(sent.status.ok());
    CHECK(sent.manifestName.empty());
}

TEST_CASE("the clean step removes only exports nothing can use", "[core][enginelibrary]")
{
    Fixture f("lib-clean");
    const std::string key = f.assetKey();
    const fs::path current = makeCached(f, key);
    const fs::path stale = makeCached(f, "ffffffffffffffff");
    ExportShaping shaping;
    shaping.packOrm = true;

    const LibraryCacheClean dry = cleanLibraryCache(f.library, shaping, {}, true);
    CHECK(dry.removed == 1);
    CHECK(dry.kept == 1);
    CHECK(fs::exists(stale));

    const LibraryCacheClean real = cleanLibraryCache(f.library, shaping, {}, false);
    CHECK(real.removed == 1);
    CHECK_FALSE(fs::exists(stale));
    CHECK(fs::exists(current));
    CHECK(fs::exists(f.library.assetItems / "chair_oak" / "asset.blend"));
}

TEST_CASE("an export that fits the shaping of any engine is kept", "[core][enginelibrary]")
{
    Fixture f("lib-clean-any");
    const fs::path current = makeCached(f, f.assetKey());
    const fs::path stale = makeCached(f, "ffffffffffffffff");
    ExportShaping other;
    ExportShaping packed;
    packed.packOrm = true;

    const LibraryCacheClean only = cleanLibraryCache(f.library, std::vector<ExportShaping>{other}, {}, true);
    CHECK(only.removed == 2);

    const LibraryCacheClean both = cleanLibraryCache(f.library, std::vector<ExportShaping>{other, packed}, {}, false);
    CHECK(both.removed == 1);
    CHECK(both.kept == 1);
    CHECK_FALSE(fs::exists(stale));
    CHECK(fs::exists(current));
}

TEST_CASE("the engine clean step leaves a dry run alone and keeps what a link can use", "[core][enginelibrary]")
{
    Fixture f("lib-clean-engine");
    const fs::path current = makeCached(f, f.assetKey());
    const fs::path stale = makeCached(f, "ffffffffffffffff");
    const Project project{};

    const LibraryCacheClean dry = cleanEngineLibraryCache(f.library, project, true);
    CHECK(dry.removed == 1);
    CHECK(dry.kept == 1);
    CHECK(dry.bytes > 0);
    CHECK(fs::exists(stale));

    const LibraryCacheClean real = cleanEngineLibraryCache(f.library, project, false);
    CHECK(real.removed == 1);
    CHECK_FALSE(fs::exists(stale));
    CHECK(fs::exists(current));

    const LibraryCacheClean again = cleanEngineLibraryCache(f.library, project, false);
    CHECK(again.removed == 0);
    CHECK(again.kept == 1);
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

// A request for the library materials given, run by the fake Blender.
LibraryExportRequest manyRequest(const Fixture& f, const std::vector<std::string>& ids)
{
    LibraryExportRequest request;
    request.library = f.library;
    request.link = "unreal";
    request.shaping.packOrm = true;
    request.blender = inspectBlender(makeFakeBlender(f.dir.path() / "blender", "5.2.0", "ok"));
    request.run.scriptsFolder = makeFakeScripts(f.dir.path() / "scripts");
    for (const std::string& id : ids) request.wanted.push_back(LibraryWanted{LibraryEntryKind::Material, id, {}});
    return request;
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

TEST_CASE("every missing library export is made in one Blender session, in the order wanted", "[core][enginelibrary]")
{
    IsolatedUser user("lib-many-user");
    Fixture f("lib-many");
    writeLibraryMaterial(f, "oak_planks");
    writeLibraryMaterial(f, "slate_tiles");
    const LibraryExportRequest request = manyRequest(f, {"oak_planks", "slate_tiles"});
    const LibraryExportOutcome first = prepareLibraryExports(request);
    requireOk(first.status);
    CHECK(first.made == 2);
    CHECK(first.reused == 0);
    REQUIRE(first.exports.size() == 2);
    CHECK(first.exports[0].id == "oak_planks");
    CHECK(first.exports[1].id == "slate_tiles");
    for (const LibraryExport& e : first.exports) {
        CHECK(fs::is_regular_file(e.folder / "export.json"));
        CHECK(fs::is_regular_file(e.folder / e.materialsFile));
    }
    CHECK(fakeTasks(f) == std::vector<std::string>{"export_library_many"});
    CHECK(makingFolders(f.library.root).empty());

    const LibraryExportOutcome again = prepareLibraryExports(request);
    requireOk(again.status);
    CHECK(again.made == 0);
    CHECK(again.reused == 2);
    CHECK(fakeTasks(f).size() == 1);
}

TEST_CASE("a failed library export ends the outcome at it, and the exports made beside it are kept", "[core][enginelibrary]")
{
    IsolatedUser user("lib-many-fail-user");
    Fixture f("lib-many-fail");
    writeLibraryMaterial(f, "broken_stone");
    writeLibraryMaterial(f, "oak_planks");
    const LibraryExportOutcome out = prepareLibraryExports(manyRequest(f, {"broken_stone", "oak_planks"}));
    REQUIRE_FALSE(out.status.ok());
    CHECK(out.status.code == ErrorCode::BlenderFailed);
    CHECK(out.status.message.find("broken_stone") != std::string::npos);
    CHECK(out.exports.empty());
    CHECK(makingFolders(f.library.root).empty());

    const LibraryExportOutcome next = prepareLibraryExports(manyRequest(f, {"oak_planks"}));
    requireOk(next.status);
    CHECK(next.reused == 1);
    CHECK(next.made == 0);
}

TEST_CASE("a Blender session that fails fails every export it was making and leaves no temporary folder", "[core][enginelibrary]")
{
    IsolatedUser user("lib-many-crash-user");
    Fixture f("lib-many-crash");
    writeLibraryMaterial(f, "oak_planks");
    writeLibraryMaterial(f, "slate_tiles");
    LibraryExportRequest request = manyRequest(f, {"oak_planks", "slate_tiles"});
    std::ofstream(f.dir.path() / "blender" / "fake_mode.txt") << "fail";
    const LibraryExportOutcome out = prepareLibraryExports(request);
    CHECK_FALSE(out.status.ok());
    CHECK(out.made == 0);
    CHECK(out.exports.empty());
    CHECK(makingFolders(f.library.root).empty());
}

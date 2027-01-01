#include "NativeTestScene.h"
#include "../SchemaSupport.h"

#include <plynth/core/Build.h>
#include <plynth/core/EngineLink.h>
#include <plynth/core/Export.h>
#include <plynth/core/UnrealLink.h>
#include <plynth/core/Project.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/native/LinkBundle.h>
#include <plynth/core/native/NativeExport.h>
#include <plynth/core/native/NativeLibrarySend.h>

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <fstream>
#include <regex>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

nlohmann::json plain(const Json& json)
{
    return nlohmann::json::parse(json.dump());
}

nlohmann::json readJson(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return nlohmann::json::parse(in);
}

// The sample scene with its library placement, its bundle, and a library folder, with no Blender anywhere.
struct Fixture {
    explicit Fixture(const std::string& tag) : dir(tag), library(libraryPaths(dir.path() / "lib")), scene(sampleScene(dir.path()))
    {
        out = dir.path() / "out";
        fs::create_directories(out);
        made = makeLinkBundle(scene, out, &library, {}, LinkBundleSettings{});
        requireOk(made.status);
    }

    TempDir dir;
    LibraryPaths library;
    NativeScene scene;
    fs::path out;
    LinkBundleMade made;
};

}

TEST_CASE("a native library send writes the manifest from the scene", "[core][native][library]") {
    Fixture f("nlib-manifest");
    const NativeLibraryOutcome sent = writeNativeLibrary(f.scene, f.made.bundle, f.library, f.out, "Sample");
    requireOk(sent.status);
    CHECK(sent.manifestName == "Sample_library.json");
    CHECK(sent.made == 1);
    CHECK(sent.reused == 0);

    const nlohmann::json manifest = readJson(f.out / "Sample_library.json");
    INFO(schemaProblem("library-manifest.schema.json", manifest));
    CHECK(schemaProblem("library-manifest.schema.json", manifest).empty());
    REQUIRE(manifest.at("assets").size() == 1);
    const nlohmann::json& asset = manifest.at("assets")[0];
    CHECK(asset.at("id") == "chair_oak");
    CHECK(asset.at("key") == "0123456789abcdef");
    CHECK(asset.at("variant") == "ab12cd");
    CHECK(asset.at("mesh_file") == "ChairOak.fbx");
    CHECK(asset.at("materials_file") == "ChairOak_materials.json");
    CHECK(manifest.at("materials").empty());

    // The mesh names are the names the bundle gives the plugin, so the Python link finds each mesh by them.
    const LinkBundleMesh* library = nullptr;
    for (const LinkBundleMesh& mesh : f.made.bundle.meshes) {
        if (mesh.library) library = &mesh;
    }
    REQUIRE(library != nullptr);
    REQUIRE(asset.at("meshes").size() == 1);
    CHECK(asset.at("meshes")[0].at("name") == library->asset);
    CHECK(asset.at("meshes")[0].at("triangles") == library->triangles);

    const fs::path folder = pathFromUtf8(asset.at("folder").get<std::string>());
    CHECK_FALSE(fs::exists(folder / "ChairOak.fbx"));
    CHECK(asset.at("plugin_built") == true);
    CHECK(fs::is_regular_file(folder / "Textures" / "wall.png"));
    CHECK(fs::file_size(folder / "Textures" / "wall.png") == fs::file_size(f.scene.materials[0].textures[0].file));
    CHECK(fs::exists(f.library.root / "cache" / "glb"));
}

TEST_CASE("the materials file of a native library asset names its slots and textures", "[core][native][library]") {
    Fixture f("nlib-materials");
    const NativeLibraryOutcome sent = writeNativeLibrary(f.scene, f.made.bundle, f.library, f.out, "Sample");
    requireOk(sent.status);
    REQUIRE(sent.exports.size() == 1);
    const nlohmann::json materials = readJson(sent.exports[0].folder / sent.exports[0].materialsFile);
    INFO(schemaProblem("export-materials.schema.json", materials));
    CHECK(schemaProblem("export-materials.schema.json", materials).empty());
    CHECK(materials.at("materials").size() == 2);
    CHECK(materials.at("slots").size() == 2);
    bool wallSlot = false;
    for (const nlohmann::json& slot : materials.at("slots")) {
        if (slot.at("slot") == "wall") {
            wallSlot = true;
            CHECK(slot.at("material") == "brick_red");
        }
    }
    CHECK(wallSlot);
    for (const nlohmann::json& material : materials.at("materials")) {
        if (material.at("key") == "brick_red") CHECK(material.at("textures").at("base_color") == "Textures/wall.png");
    }

    // Every texture once by content hash, with the file inside the asset's folder.
    REQUIRE(sent.textures.size() == 1);
    CHECK(sent.textures[0].hash == "0123456789abcdef");
    CHECK(sent.textures[0].file.filename() == "wall.png");
    CHECK(sent.textures[0].role == "base_color");
}

TEST_CASE("the materials file of a native library asset has a class for each material", "[core][native][library][class]") {
    Fixture f("nlib-class");
    // The asset's own material goes by its name, not by the asset's id, and a library material on a slot by its own id.
    f.scene.materials[0].key = "asset:chair_oak:Leather seat";
    f.scene.materials[1].key = "asset:chair_oak:library:grey_tile";
    f.scene.materials[1].library = "grey_tile";
    const NativeLibraryOutcome sent = writeNativeLibrary(f.scene, f.made.bundle, f.library, f.out, "Sample");
    requireOk(sent.status);
    REQUIRE(sent.exports.size() == 1);
    const nlohmann::json file = readJson(sent.exports[0].folder / sent.exports[0].materialsFile);
    CHECK(schemaProblem("export-materials.schema.json", file).empty());
    REQUIRE(file.at("materials").size() == 2);
    for (const nlohmann::json& m : file.at("materials")) {
        CHECK(m.at("class") == (m.at("material").is_null() ? "fabric" : "ceramic"));
    }
    CHECK(file.at("classes").size() == 2);
}

TEST_CASE("pictures of equal bytes and different kinds of a native library asset stay two files", "[core][native][library]") {
    Fixture f("nlib-kinds");
    // A white transmission map has the bytes of a white base colour, and an engine reads the two differently.
    NativeMaterial& wall = f.scene.materials[0];
    REQUIRE(wall.textures.size() == 1);
    LibraryTexture glass = wall.textures[0];
    glass.role = "transmission";
    glass.colourSpace = "linear";
    glass.file = wall.textures[0].file.parent_path() / "glass.png";
    fs::copy_file(wall.textures[0].file, glass.file);
    wall.textures.push_back(glass);
    const NativeLibraryOutcome sent = writeNativeLibrary(f.scene, f.made.bundle, f.library, f.out, "Sample");
    requireOk(sent.status);
    REQUIRE(sent.exports.size() == 1);
    const nlohmann::json materials = readJson(sent.exports[0].folder / sent.exports[0].materialsFile);
    INFO(schemaProblem("export-materials.schema.json", materials));
    CHECK(schemaProblem("export-materials.schema.json", materials).empty());
    bool found = false;
    for (const nlohmann::json& material : materials.at("materials")) {
        if (material.at("key") != "brick_red") continue;
        found = true;
        CHECK(material.at("textures").at("base_color") == "Textures/wall.png");
        CHECK(material.at("textures").at("transmission") == "Textures/glass.png");
    }
    CHECK(found);
    CHECK(sent.textures.size() == 2);
}

TEST_CASE("a second native library send reuses the asset folder and sends each asset once", "[core][native][library]") {
    Fixture f("nlib-reuse");
    // The same asset placed twice makes one entry.
    NativeInstance again = f.scene.instances[2];
    again.object = "f1_o2_Door";
    again.id = "o2";
    f.scene.instances.push_back(again);
    const NativeLibraryOutcome first = writeNativeLibrary(f.scene, f.made.bundle, f.library, f.out, "Sample");
    requireOk(first.status);
    CHECK(first.exports.size() == 1);
    CHECK(first.made == 1);
    const NativeLibraryOutcome second = writeNativeLibrary(f.scene, f.made.bundle, f.library, f.out, "Sample");
    requireOk(second.status);
    CHECK(second.made == 0);
    CHECK(second.reused == 1);
    CHECK(second.exports == first.exports);
}

TEST_CASE("a building with no library asset gets no manifest", "[core][native][library]") {
    Fixture f("nlib-none");
    f.scene.instances[2].library.reset();
    LinkBundleMade plainBundle = makeLinkBundle(f.scene, f.out, &f.library, {}, LinkBundleSettings{});
    requireOk(plainBundle.status);
    const NativeLibraryOutcome sent = writeNativeLibrary(f.scene, plainBundle.bundle, f.library, f.out, "Sample");
    requireOk(sent.status);
    CHECK(sent.manifestName.empty());
    CHECK_FALSE(fs::exists(f.out / "Sample_library.json"));
}

TEST_CASE("a missing library texture is a plain error", "[core][native][library]") {
    Fixture f("nlib-missing");
    fs::remove(f.scene.materials[0].textures[0].file);
    const NativeLibraryOutcome sent = writeNativeLibrary(f.scene, f.made.bundle, f.library, f.out, "Sample");
    CHECK(sent.status.code == ErrorCode::NotFound);
    CHECK(sent.manifestName.empty());
}

TEST_CASE("a native link export with a library writes the manifest and counts the assets", "[core][native][library]") {
    TempDir dir("nlib-export");
    Project project = makeNewProject();
    project.settings.name = "Sample";
    NativeScene scene = sampleScene(dir.path());
    fs::create_directories(buildFolder(dir.path()));
    requireOk(writeGlb(scene, buildFolder(dir.path()) / std::string(kBuildGlbFileName)));
    ExportRequest r;
    r.projectFolder = dir.path();
    r.project = project;
    r.settings.profile = ExportProfile::Unreal;
    r.settings.force = true;
    r.library = libraryPaths(dir.path() / "lib");
    r.outputFolder = buildFolder(dir.path()) / "links" / "unreal" / "out";
    const ExportReport report = runExport(r);
    requireOk(report.status);
    CHECK(report.libraryMade == 1);
    CHECK(report.libraryReused == 0);
    REQUIRE_FALSE(report.libraryManifestFile.empty());
    CHECK(report.libraryManifestFile.filename() == "Sample_library.json");
    CHECK(fs::is_regular_file(report.libraryManifestFile));

    // The materials file of a link names files that exist beside it, as hard links of the library's own files.
    const nlohmann::json materials = readJson(report.materialsFile);
    bool named = false;
    for (const nlohmann::json& material : materials.at("materials")) {
        const nlohmann::json& file = material.at("textures").at("base_color");
        if (file.is_string()) {
            named = true;
            INFO(file.get<std::string>());
            CHECK(fs::is_regular_file(r.outputFolder / pathFromUtf8(file.get<std::string>())));
        }
    }
    CHECK(named);

    const ExportReport again = runExport(r);
    requireOk(again.status);
    CHECK(again.libraryMade == 0);
    CHECK(again.libraryReused == 1);
    // Nothing changed, so the second export kept the first one's files.
    CHECK(again.kept);
    CHECK(fs::is_regular_file(again.linkBundleFile));

    // Any change to the settings the steps read makes the export again.
    ExportRequest changed = r;
    changed.settings.shaping.lodCount = r.settings.shaping.lodCount + 1;
    const ExportReport third = runExport(changed);
    requireOk(third.status);
    CHECK_FALSE(third.kept);
}

TEST_CASE("a texture the build wrote without a hash gets one when it is read", "[core][native][library]") {
    TempDir dir("nlib-hash");
    NativeScene scene = sampleScene(dir.path());
    scene.materials[0].textures[0].hash.clear();
    const fs::path file = dir.path() / "nohash.glb";
    requireOk(writeGlb(scene, file));
    const GlbRead read = readGlb(file);
    requireOk(read.status);
    bool found = false;
    for (const NativeMaterial& m : read.scene.materials) {
        for (const LibraryTexture& t : m.textures) {
            found = true;
            CHECK(t.hash.size() == 16);
        }
    }
    CHECK(found);
}

TEST_CASE("a native link export gives the Unreal job its meshes from the bundle", "[core][native][library]") {
    TempDir dir("nlib-job");
    Project project = makeNewProject();
    project.settings.name = "Sample";
    NativeScene scene = sampleScene(dir.path());
    fs::create_directories(buildFolder(dir.path()));
    requireOk(writeGlb(scene, buildFolder(dir.path()) / std::string(kBuildGlbFileName)));
    const fs::path work = buildFolder(dir.path()) / "links" / "unreal";
    ExportRequest r;
    r.projectFolder = dir.path();
    r.project = project;
    r.settings.profile = ExportProfile::Unreal;
    r.settings.force = true;
    r.library = libraryPaths(dir.path() / "lib");
    r.outputFolder = work / "out";
    const ExportReport report = runExport(r);
    requireOk(report.status);

    EngineDelivery delivery;
    delivery.projectFolder = dir.path();
    delivery.project = project;
    delivery.exported = &report;
    delivery.workFolder = work;
    delivery.jobId = "link-test";
    const nlohmann::json job = nlohmann::json::parse(makeUnrealJob(delivery, UnrealJobChecks{}, work / "result.json").dump());
    REQUIRE(job.at("meshes").size() == 1);
    const nlohmann::json& entry = job.at("meshes")[0];
    CHECK(entry.at("file") == "Sample_link.json");
    CHECK(entry.at("group") == "shell");
    CHECK_FALSE(entry.at("assets").empty());
    for (const nlohmann::json& asset : entry.at("assets")) CHECK(asset.at("asset").get<std::string>().rfind("SM_", 0) == 0);

    // The bundle puts building meshes flat in Meshes and library meshes in the shared library, under the building.
    std::ifstream in(report.linkBundleFile, std::ios::binary);
    const nlohmann::json bundle = nlohmann::json::parse(in);
    CHECK(bundle.at("settings").at("content_root") == "/Game/Plynth/Sample");
    bool library = false;
    for (const nlohmann::json& mesh : bundle.at("meshes")) {
        if (mesh.contains("library")) {
            library = true;
            CHECK(mesh.at("folder") == "Assets/ChairOak");
        } else {
            CHECK(mesh.at("folder") == "Meshes");
        }
    }
    CHECK(library);
}

namespace {

// Runs the Unreal link's own materials file reader (materials_file.py) on a file. True when it accepts it.
bool pythonAccepts(const fs::path& file)
{
    const fs::path script = fs::path(PLYNTH_SOURCE_DIR) / "engines" / "unreal";
    const std::string command = "python -I -c \"import sys; sys.path.insert(0, sys.argv[1]); from plynth_unreal import materials_file; materials_file.read(sys.argv[2])\" \"" +
                                script.string() + "\" \"" + file.string() + "\" > nul 2>&1";
    return std::system(("\"" + command + "\"").c_str()) == 0;
}

}

TEST_CASE("the materials files of a native link follow the schema and the Unreal reader", "[core][native][library]") {
    TempDir dir("nlib-valid");
    Project project = makeNewProject();
    project.settings.name = "Sample";
    NativeScene scene = sampleScene(dir.path());
    // An asset material in the building scene, as the native build merges it, with a name the engine side must not see.
    NativeMaterial asset = plainMaterial("asset:chair_oak:AR3DMat PBR Brushed Aluminum", "AR3DMat PBR.001");
    asset.hash = std::string(40, 'd');
    scene.materials.push_back(asset);
    scene.instances[2].materials = {asset.key, "white_trim"};
    fs::create_directories(buildFolder(dir.path()));
    requireOk(writeGlb(scene, buildFolder(dir.path()) / std::string(kBuildGlbFileName)));
    ExportRequest r;
    r.projectFolder = dir.path();
    r.project = project;
    r.settings.profile = ExportProfile::Unreal;
    r.settings.force = true;
    r.library = libraryPaths(dir.path() / "lib");
    r.outputFolder = buildFolder(dir.path()) / "links" / "unreal" / "out";
    const ExportReport report = runExport(r);
    requireOk(report.status);

    const std::regex keyForm("^[A-Za-z0-9_]+$");
    const nlohmann::json building = readJson(report.materialsFile);
    INFO(schemaProblem("export-materials.schema.json", building));
    CHECK(schemaProblem("export-materials.schema.json", building).empty());
    for (const nlohmann::json& material : building.at("materials")) {
        CHECK(std::regex_match(material.at("key").get<std::string>(), keyForm));
        CHECK(material.at("key").get<std::string>().rfind("asset", 0) != 0);
    }
    for (const nlohmann::json& slot : building.at("slots")) CHECK(std::regex_match(slot.at("slot").get<std::string>(), keyForm));
    CHECK(pythonAccepts(report.materialsFile));

    const nlohmann::json manifest = readJson(report.libraryManifestFile);
    REQUIRE(manifest.at("assets").size() == 1);
    const nlohmann::json& item = manifest.at("assets")[0];
    const fs::path assetFile = pathFromUtf8(item.at("folder").get<std::string>()) / item.at("materials_file").get<std::string>();
    const nlohmann::json assetMaterials = readJson(assetFile);
    CHECK(schemaProblem("export-materials.schema.json", assetMaterials).empty());
    for (const nlohmann::json& material : assetMaterials.at("materials")) CHECK(std::regex_match(material.at("key").get<std::string>(), keyForm));
    for (const nlohmann::json& slot : assetMaterials.at("slots")) CHECK(std::regex_match(slot.at("slot").get<std::string>(), keyForm));
    CHECK(pythonAccepts(assetFile));
}

namespace {

// The number of names a file has.
std::uintmax_t linksOf(const fs::path& file)
{
    std::error_code ec;
    return fs::hard_link_count(file, ec);
}

}

TEST_CASE("a native library send and a link export never link to the library's files", "[core][native][library]") {
    TempDir dir("nlib-nolinks");
    Project project = makeNewProject();
    project.settings.name = "Sample";
    NativeScene scene = sampleScene(dir.path());
    // The texture lives in the library, as every real one does.
    const LibraryPaths library = libraryPaths(dir.path() / "lib");
    const fs::path original = library.assetItems / "chair_oak" / "textures" / "wall.png";
    fs::create_directories(original.parent_path());
    fs::copy_file(scene.materials[0].textures[0].file, original, fs::copy_options::overwrite_existing);
    scene.materials[0].textures[0].file = original;
    fs::create_directories(buildFolder(dir.path()));
    requireOk(writeGlb(scene, buildFolder(dir.path()) / std::string(kBuildGlbFileName)));

    // An older version left a hard link where the copy goes.
    const fs::path cached = library.root / "cache" / "native-library";
    ExportRequest r;
    r.projectFolder = dir.path();
    r.project = project;
    r.settings.profile = ExportProfile::Unreal;
    r.settings.force = true;
    r.library = library;
    r.outputFolder = buildFolder(dir.path()) / "links" / "unreal" / "out";
    const ExportReport first = runExport(r);
    requireOk(first.status);
    // Put links where the copies are, as the old version did, then send again.
    std::vector<fs::path> copies;
    for (fs::recursive_directory_iterator it(cached), end; it != end; ++it) {
        if (it->is_regular_file() && it->path().filename() == "wall.png") copies.push_back(it->path());
    }
    fs::create_directories(r.outputFolder / "Textures");
    for (const fs::path& copy : copies) {
        fs::remove(copy);
        fs::create_hard_link(original, copy);
    }
    REQUIRE_FALSE(copies.empty());
    CHECK(linksOf(original) > 1);
    r.settings.shaping.lodCount += 1; // another export, not the kept one
    const ExportReport second = runExport(r);
    requireOk(second.status);

    CHECK(linksOf(original) == 1);
    for (fs::recursive_directory_iterator it(dir.path() / "lib"), end; it != end; ++it) {
        if (it->is_regular_file()) CHECK(linksOf(it->path()) == 1);
    }
    for (fs::recursive_directory_iterator it(r.outputFolder), end; it != end; ++it) {
        if (it->is_regular_file()) CHECK(linksOf(it->path()) == 1);
    }
    // The copies hold the same bytes as the original.
    for (const fs::path& copy : copies) CHECK(fs::file_size(copy) == fs::file_size(original));
}

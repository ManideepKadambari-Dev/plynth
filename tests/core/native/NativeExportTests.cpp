#include "../MaterialCatalogSupport.h"
#include "../RoomFixtures.h"
#include "NativeTestScene.h"

#include "native/SurfaceNumbers.h"

#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/ExportAssembly.h>
#include <plynth/core/GameplayData.h>
#include <plynth/core/MaterialDescription.h>
#include <plynth/core/Project.h>
#include <plynth/core/native/NativeBuild.h>
#include <plynth/core/native/NativeExport.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <map>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// A project folder with a native build in it.
struct Fixture {
    explicit Fixture(const std::string& tag) : dir(tag)
    {
        project = makeNewProject();
        project.settings.name = "Sample";
        scene = sampleScene(dir.path());
        scene.instances[2].library.reset();
        fs::create_directories(buildFolder(dir.path()));
        requireOk(writeGlb(scene, buildFolder(dir.path()) / std::string(kBuildGlbFileName)));
    }

    ExportRequest request() const
    {
        ExportRequest r;
        r.projectFolder = dir.path();
        r.project = project;
        return r;
    }

    TempDir dir;
    Project project;
    NativeScene scene;
};

}

TEST_CASE("a native export needs a native build", "[core][native][export]") {
    TempDir dir("nexport-none");
    Project project = makeNewProject();
    ExportRequest r;
    r.projectFolder = dir.path();
    r.project = project;
    const ExportReport report = runExport(r);
    CHECK(report.status.code == ErrorCode::NotFound);
    CHECK(report.status.message == "Build the project first.");
}

TEST_CASE("a native export writes GLB files, the materials file and its report", "[core][native][export]") {
    Fixture f("nexport-plain");
    ExportRequest request = f.request();
    request.settings.force = true;
    const ExportReport report = runExport(request);
    requireOk(report.status);
    CHECK_FALSE(report.checks.empty());
    CHECK(report.format == "glb");
    CHECK(report.exported);
    REQUIRE_FALSE(report.files.empty());
    for (const fs::path& file : report.files) {
        CHECK(file.extension() == ".glb");
        CHECK(fs::is_regular_file(file));
    }
    CHECK(fs::is_regular_file(report.materialsFile));
    CHECK(fs::is_regular_file(report.reportFile));
    CHECK(report.steps.front().step == "prepare");

    const GlbRead read = readGlb(report.files.front());
    requireOk(read.status);
    CHECK(read.scene.instances.size() == 3);

    const ExportReportRead again = readExportReport(f.dir.path());
    requireOk(again.status);
    CHECK(again.report.format == "glb");
}

TEST_CASE("textures of a native export are byte for byte copies", "[core][native][export]") {
    Fixture f("nexport-textures");
    ExportRequest request = f.request();
    request.settings.force = true;
    const ExportReport report = runExport(request);
    requireOk(report.status);
    REQUIRE(report.textureCount == 1);
    const fs::path copy = report.texturesFolder / "wall.png";
    REQUIRE(fs::is_regular_file(copy));
    CHECK(fs::file_size(copy) == fs::file_size(f.scene.materials[0].textures[0].file));
}

TEST_CASE("a plain export with the far version on writes it beside the building, and off takes it away again", "[core][native][export][far]") {
    Fixture f("nexport-far");
    f.scene.instances[0].kind = "walls";
    f.scene.instances[1].kind = "walls";
    requireOk(writeGlb(f.scene, buildFolder(f.dir.path()) / std::string(kBuildGlbFileName)));
    ExportRequest request = f.request();
    request.settings.force = true;
    request.project.settings.budget.farProxy.chosen = true;
    request.project.settings.budget.farProxy.enabled = true;
    request.project.settings.budget.farProxy.textureSize = 128;
    const ExportReport report = runExport(request);
    requireOk(report.status);
    REQUIRE(report.budget.farOutput.has_value());
    CHECK(report.budget.farOutput->file == "Sample_Far.glb");
    const fs::path folder = report.files.front().parent_path();
    CHECK(fs::is_regular_file(folder / "Sample_Far.glb"));
    CHECK(fs::is_regular_file(report.texturesFolder / "Sample_Far_BaseColor.png"));
    const GlbRead building = readGlb(report.files.front());
    requireOk(building.status);
    CHECK(building.scene.instances.size() == 3);
    for (const NativeInstance& inst : building.scene.instances) CHECK(inst.object.find("_Far") == std::string::npos);

    request.project.settings.budget.farProxy.enabled = false;
    const ExportReport without = runExport(request);
    requireOk(without.status);
    CHECK_FALSE(without.budget.farOutput.has_value());
    CHECK_FALSE(fs::exists(folder / "Sample_Far.glb"));
}

TEST_CASE("a native export refuses a format other than glb", "[core][native][export]") {
    Fixture f("nexport-format");
    ExportRequest r = f.request();
    r.format = "fbx";
    const ExportReport report = runExport(r);
    CHECK(report.status.code == ErrorCode::InvalidValue);
    CHECK_FALSE(report.exported);
}

TEST_CASE("a native link export writes the bundle, the assembly and the mesh files", "[core][native][export]") {
    Fixture f("nexport-link");
    ExportRequest r = f.request();
    r.settings.profile = ExportProfile::Unreal;
    r.settings.force = true;
    r.outputFolder = buildFolder(f.dir.path()) / "links" / "unreal" / "out";
    const ExportReport report = runExport(r);
    requireOk(report.status);
    CHECK_FALSE(report.checks.empty());
    CHECK(fs::is_regular_file(report.linkBundleFile));
    CHECK(report.linkBundleFile.filename() == "Sample_link.json");
    CHECK(fs::is_regular_file(report.assemblyFile));
    CHECK(fs::is_directory(r.outputFolder / "Meshes"));
    std::size_t meshFiles = 0;
    std::string names;
    for (const auto& entry : fs::directory_iterator(r.outputFolder / "Meshes")) {
        names += entry.path().filename().string() + " ";
        meshFiles += entry.path().extension() == ".glb" ? 1 : 0;
    }
    INFO(names);
    // The two cubes of the scene, and the simpler distance versions a link export always adds.
    CHECK(meshFiles >= 2);
    std::ifstream bundleFile(report.linkBundleFile, std::ios::binary);
    const nlohmann::json bundle = nlohmann::json::parse(bundleFile);
    CHECK(bundle.at("meshes").size() == meshFiles);
}

TEST_CASE("the link bundle says whether the quality target uses Nanite", "[core][native][export]") {
    for (const bool nanite : {true, false}) {
        INFO(nanite);
        Fixture f("nexport-nanite");
        ExportRequest r = f.request();
        r.settings.profile = ExportProfile::Unreal;
        r.settings.force = true;
        r.settings.shaping.nanite = nanite;
        r.outputFolder = buildFolder(f.dir.path()) / "links" / "unreal" / "out";
        const ExportReport report = runExport(r);
        requireOk(report.status);
        std::ifstream bundleFile(report.linkBundleFile, std::ios::binary);
        CHECK(nlohmann::json::parse(bundleFile).at("settings").at("nanite") == nanite);
    }
}

TEST_CASE("a native link export boxes a door leaf that has no collision of its own", "[core][native][export]") {
    Fixture f("nexport-leaf");
    NativeMesh& leaf = f.scene.meshes[f.scene.instances[2].mesh];
    leaf.collision = AssemblyCollision::None;
    leaf.hulls.clear();
    setMeshHash(leaf);
    requireOk(writeGlb(f.scene, buildFolder(f.dir.path()) / std::string(kBuildGlbFileName)));
    ExportRequest r = f.request();
    r.settings.profile = ExportProfile::Unreal;
    r.settings.force = true;
    r.outputFolder = buildFolder(f.dir.path()) / "links" / "unreal" / "out";
    const ExportReport report = runExport(r);
    requireOk(report.status);
    std::ifstream in(r.outputFolder / "Sample_openings.json", std::ios::binary);
    REQUIRE(in);
    const nlohmann::json openings = nlohmann::json::parse(in);
    REQUIRE(openings.at("pieces").size() == 1);
    CHECK(openings.at("pieces")[0].at("collision") == "box");
}

TEST_CASE("a link export carries the light limits, the IES profiles, the door tags and the far version", "[core][native][export]") {
    Fixture f("nexport-lights");
    f.project = splitHouseProject();
    f.project.settings.name = "Sample";
    f.project.settings.budget.lights = 24;
    f.project.settings.budget.farProxy.textureSize = 128;
    LightMarker lamp;
    lamp.id = "l1";
    lamp.x = 1.5;
    lamp.y = 2.0;
    lamp.z = 2.7;
    lamp.fixture = "downlight";
    lamp.lumens = 800.0;
    lamp.ies = "downlight_wide";
    f.project.plan.floors[0].lights.push_back(lamp);
    f.scene.instances[2].tags = {"Plynth.Part", "Part.Kind:door"};
    requireOk(writeGlb(f.scene, buildFolder(f.dir.path()) / std::string(kBuildGlbFileName)));
    ExportRequest r = f.request();
    r.settings.profile = ExportProfile::Unreal;
    r.settings.force = true;
    r.outputFolder = buildFolder(f.dir.path()) / "links" / "unreal" / "out";
    fs::create_directories(r.outputFolder / "IES");
    std::ofstream(r.outputFolder / "IES" / "gone.ies") << "old";
    const ExportReport report = runExport(r);
    requireOk(report.status);

    std::ifstream in(report.assemblyFile, std::ios::binary);
    const nlohmann::json assembly = nlohmann::json::parse(in);
    CHECK(assembly.at("budgets") == nlohmann::json{{"lights", 24}, {"shadowed_lights", nullptr}});
    int profiles = 0;
    int doors = 0;
    for (const nlohmann::json& c : assembly.at("components")) {
        if (c.at("kind") == "light" && c.value("ies", std::string()) == "downlight_wide") ++profiles;
        if (c.at("kind") != "door") continue;
        ++doors;
        CHECK(c.at("tags") == nlohmann::json::array({"Plynth.Door"}));
    }
    CHECK(profiles == 1);
    CHECK(doors == 1);
    CHECK(fs::is_regular_file(r.outputFolder / "IES" / "downlight_wide.ies"));
    CHECK_FALSE(fs::exists(r.outputFolder / "IES" / "gone.ies"));

    // The report names the far version, its pictures are beside the building's textures and no other file lists them.
    REQUIRE(report.budget.farOutput);
    CHECK(report.budget.farOutput->file == "Sample_link.json");
    CHECK(fs::is_regular_file(r.outputFolder / "Textures" / report.budget.farOutput->texture));
    CHECK(report.budget.farOutput->distance == f.project.settings.budget.farProxy.distance);
    std::ifstream materials(report.materialsFile, std::ios::binary);
    const nlohmann::json listed = nlohmann::json::parse(materials);
    for (const nlohmann::json& m : listed.at("materials")) CHECK(m.at("key") != "Sample_Far");
}

TEST_CASE("the tags of a door name the rooms it joins, front side first", "[core][native][export]") {
    Project project = splitHouseProject();
    GameplayData data;
    GameplayDoor door;
    door.id = "o1";
    door.roomFront = "r2";
    data.doors.push_back(door);
    CHECK(openingPieceTags(project.plan, data, "o1", true) == std::vector<std::string>{"Plynth.Door", "Room:r2", "Room:Outside"});
    CHECK(openingPieceTags(project.plan, data, "o1", false) == std::vector<std::string>{"Plynth.Window"});
    CHECK(openingPieceTags(project.plan, data, "o9", true) == std::vector<std::string>{"Plynth.Door"});
}

TEST_CASE("the numbers of a material's extra maps come from the library", "[core][native][export][materials]") {
    TempDir dir("nexport-surface");
    const LibraryPaths paths = libraryPaths(dir.path() / "Library");
    requireOk(initLibrary(dir.path() / "Library"));
    MaterialInfo info = makeMaterialOnDisk(paths, "rough_stone", "Rough stone");
    MaterialMap& height = materialMap(info.maps, MapChannel::Height);
    height.file = "textures/height.png";
    height.origin = MapOrigin::File;
    height.detail = "height.png";
    writeBytes(paths.materialItems / "rough_stone" / "textures" / "height.png", "IMG");
    info.maps.surface.heightScale = 0.03;
    info.maps.surface.heightMidlevel = 0.25;
    requireOk(writeMaterialInfo(paths.materialItems / "rough_stone" / "info.json", info));

    NativeMaterial m;
    m.key = "Wall_Outside";
    m.library = "rough_stone";
    const std::optional<MaterialSurface> numbers = nativeSurfaceNumbers(m, paths);
    REQUIRE(numbers);
    CHECK(numbers->heightScale == Catch::Approx(0.03));
    CHECK(numbers->heightMidlevel == Catch::Approx(0.25));
    m.library = "not_there";
    CHECK_FALSE(nativeSurfaceNumbers(m, paths));
    m.library.clear();
    CHECK_FALSE(nativeSurfaceNumbers(m, paths));
    m.key = "asset:chair_oak:Seat";
    CHECK_FALSE(nativeSurfaceNumbers(m, paths));
}

TEST_CASE("a glTF metallic roughness map becomes the packed map with occlusion off", "[core][native][export][materials]") {
    NativeMaterial m;
    m.key = "asset:table:Wood";
    m.metallic = 1.0f;
    m.roughness = 0.8f;
    const auto texture = [](const char* role, const char* hash) {
        LibraryTexture t;
        t.role = role;
        t.hash = hash;
        t.file = std::string("maps/") + role + ".png";
        return t;
    };
    m.textures = {texture("base_color", "1111111111111111"), texture("metallic_roughness", "2222222222222222"),
                  texture("occlusion", "3333333333333333")};
    const std::map<std::string, std::string> files{{"1111111111111111", "Textures/Wood_BaseColor.png"},
                                                   {"2222222222222222", "Textures/Wood_MR.png"},
                                                   {"3333333333333333", "Textures/Wood_AO.png"}};
    const ExportMaterial e = nativeExportMaterial(m, files);
    CHECK(e.textures[0] == "Textures/Wood_BaseColor.png");
    CHECK(e.ormTexture == "Textures/Wood_MR.png");
    CHECK(e.textures[2].empty());
    CHECK(e.textures[3].empty());
    CHECK(e.textures[5].empty());
    CHECK(e.textureHashes.at("orm") == "2222222222222222");
    CHECK(e.textureHashes.count("metallic_roughness") == 0);
    CHECK(e.textureHashes.count("occlusion") == 0);
    CHECK(e.settings.metallicScale == Catch::Approx(1.0));
    CHECK(e.settings.roughnessScale == Catch::Approx(0.8));
    CHECK(e.settings.occlusionStrength == Catch::Approx(0.0));
}

TEST_CASE("a real packed map keeps its occlusion and wins over a metallic roughness map", "[core][native][export][materials]") {
    NativeMaterial m;
    m.key = "asset:lamp:Metal";
    LibraryTexture orm;
    orm.role = "orm";
    orm.hash = "aaaaaaaaaaaaaaaa";
    orm.file = "maps/orm.png";
    LibraryTexture pair = orm;
    pair.role = "metallic_roughness";
    pair.hash = "bbbbbbbbbbbbbbbb";
    pair.file = "maps/mr.png";
    m.textures = {pair, orm};
    const ExportMaterial e = nativeExportMaterial(m, {});
    CHECK(e.ormTexture == "maps/orm.png");
    CHECK(e.textureHashes.at("orm") == "aaaaaaaaaaaaaaaa");
    CHECK(e.settings.occlusionStrength == Catch::Approx(1.0));
}

TEST_CASE("a material without a metallic roughness map keeps its values", "[core][native][export][materials]") {
    NativeMaterial m;
    m.key = "plain";
    m.metallic = 0.0f;
    m.roughness = 0.4f;
    const ExportMaterial e = nativeExportMaterial(m, {});
    CHECK(e.ormTexture.empty());
    CHECK(e.metallic == Catch::Approx(0.0));
    CHECK(e.roughness == Catch::Approx(0.4));
    CHECK(e.settings.metallicScale == Catch::Approx(1.0));
    CHECK(e.settings.roughnessScale == Catch::Approx(1.0));
    CHECK(e.settings.occlusionStrength == Catch::Approx(1.0));
}

TEST_CASE("a texture key names the hash and the kind of picture its role makes it", "[core][native][export][materials]") {
    const auto key = [](const char* role) {
        LibraryTexture t;
        t.hash = "abcdefabcdefabcd";
        t.role = role;
        return nativeTextureKey(t);
    };
    for (const char* role : {"base_color", "emission", "specular_tint", "sheen_tint"}) CHECK(key(role) == "abcdefabcdefabcd:colour");
    for (const char* role : {"normal", "coat_normal"}) CHECK(key(role) == "abcdefabcdefabcd:normal");
    CHECK(key("height") == "abcdefabcdefabcd:height");
    CHECK(key("subsurface_radius") == "abcdefabcdefabcd:radius");
    for (const char* role : {"roughness", "metallic", "opacity", "occlusion", "orm", "metallic_roughness", "specular", "transmission", "coat"}) {
        CHECK(key(role) == "abcdefabcdefabcd:mask");
    }
}

TEST_CASE("two pictures of equal bytes and different kinds keep their own files", "[core][native][export][materials]") {
    NativeMaterial m;
    m.key = "asset:vase:Glass";
    const auto texture = [](const char* role) {
        LibraryTexture t;
        t.role = role;
        t.hash = "1111111111111111";
        t.file = std::string("maps/") + role + ".png";
        return t;
    };
    m.textures = {texture("base_color"), texture("transmission")};
    const std::map<std::string, std::string> files{{"1111111111111111:colour", "Textures/base_color.png"},
                                                   {"1111111111111111:mask", "Textures/transmission.png"}};
    const ExportMaterial e = nativeExportMaterial(m, files);
    CHECK(e.textures[0] == "Textures/base_color.png");
    REQUIRE(e.extraTextures.count(MapChannel::Transmission) == 1);
    CHECK(e.extraTextures.at(MapChannel::Transmission) == "Textures/transmission.png");
}

TEST_CASE("a cut-out of a library asset keeps its opacity map, its level and its extra maps", "[core][native][export][materials]") {
    NativeMaterial m;
    m.key = "asset:plant:Leaf";
    m.alpha = NativeAlpha::Mask;
    m.alphaCutoff = 0.5f;
    m.doubleSided = true;
    const auto texture = [](const char* role, const char* hash) {
        LibraryTexture t;
        t.role = role;
        t.hash = hash;
        t.file = std::string("maps/") + role + ".png";
        return t;
    };
    m.textures = {texture("base_color", "1111111111111111"), texture("metallic_roughness", "2222222222222222"),
                  texture("opacity", "3333333333333333"), texture("specular", "4444444444444444")};
    const ExportMaterial e = nativeExportMaterial(m, {});
    CHECK(e.blend == MaterialBlend::Masked);
    CHECK(e.twoSided);
    REQUIRE(e.opacityClip.has_value());
    CHECK(*e.opacityClip == Catch::Approx(0.5));
    CHECK(e.textures[4] == "maps/opacity.png");
    CHECK(e.ormTexture == "maps/metallic_roughness.png");
    REQUIRE(e.extraTextures.count(MapChannel::Specular) == 1);
    CHECK(e.extraTextures.at(MapChannel::Specular) == "maps/specular.png");
    const MaterialDescription described = describeMaterial(e);
    CHECK(described.features == std::vector<MaterialFeature>{MaterialFeature::Specular});
    CHECK(described.overrides.blend == MaterialBlend::Masked);
    CHECK(described.overrides.twoSided);
}

TEST_CASE("a native material gets its class from its surface, its name or its transmission map", "[core][native][export][materials][class]") {
    const auto classOf = [](const std::string& key, const std::string& library = {}, const std::string& surface = {}, bool transmission = false) {
        NativeMaterial m;
        m.key = key;
        m.slot = key;
        m.library = library;
        m.surface = surface;
        if (transmission) {
            LibraryTexture t;
            t.role = "transmission";
            t.hash = "1111111111111111";
            t.file = "maps/transmission.png";
            m.textures.push_back(t);
        }
        return nativeMaterialClass(m, nullptr);
    };
    // Build slots without a library material go by their neutral surface, not by their name.
    CHECK(classOf("Glass", "", "Glass") == MaterialClass::Glass);
    CHECK(classOf("Handle", "", "Handle") == MaterialClass::Metal);
    CHECK(classOf("Ground", "", "Ground") == MaterialClass::Ground);
    CHECK(classOf("Paving", "", "Paving") == MaterialClass::Stone);
    CHECK(classOf("Light_Strip", "", "Light_Strip") == MaterialClass::Light);
    CHECK(classOf("Light_Bulb", "", "Light_Bulb") == MaterialClass::Light);
    CHECK(classOf("Oak_Floor", "", "Floor") == MaterialClass::Other);
    // Library materials without a catalog go by the words of their id, never by the slot.
    CHECK(classOf("Living_Floor", "oak_planks") == MaterialClass::Wood);
    CHECK(classOf("Glass", "red_brick") == MaterialClass::Brick);
    CHECK(classOf("Living_Floor", "clear_glass") == MaterialClass::Glass);
    CHECK(classOf("Living_Floor", "mystery") == MaterialClass::Other);
    // Asset materials go by their own name, not by the asset's, and are glass only by a transmission map.
    CHECK(classOf("asset:oak_chair:Leather seat") == MaterialClass::Fabric);
    CHECK(classOf("asset:oak_chair:Seat.001") == MaterialClass::Other);
    CHECK(classOf("asset:vase:Glass") == MaterialClass::Other);
    CHECK(classOf("asset:vase:Material.002", "", "", true) == MaterialClass::Glass);
    CHECK(classOf("asset:oak_chair:library:grey_tile", "grey_tile") == MaterialClass::Ceramic);
    // What an export step makes has no surface: the back planes, the far version, the kit's own slots.
    CHECK(classOf("Window_Back") == MaterialClass::Other);
    CHECK(classOf("Brick_House_Far") == MaterialClass::Other);
    NativeMaterial glow;
    glow.key = "Sign";
    glow.emission = {1.0f, 0.5f, 0.0f};
    glow.emissionStrength = 4.0f;
    CHECK(nativeMaterialClass(glow, nullptr) == MaterialClass::Light);
}

TEST_CASE("an entry names its neutral surface, and a glowing look none", "[core][native][export][materials][class]") {
    NativeMaterial m;
    m.key = "Glass";
    m.surface = "Glass";
    CHECK(nativeExportMaterial(m, {}).surface == "Glass");
    CHECK(nativeExportMaterial(m, {}).materialClass == MaterialClass::Glass);
    m.key = "Light_Strip";
    m.surface = "Light_Strip";
    CHECK(nativeExportMaterial(m, {}).surface.empty());
    CHECK_FALSE(takesTilingBreakup(nativeExportMaterial(m, {})));
    m.key = "Living_Floor";
    m.surface = "Floor";
    CHECK(takesTilingBreakup(nativeExportMaterial(m, {})));
}

TEST_CASE("the materials file of a plain and of a link export has the catalog's class", "[core][native][export][materials][class]") {
    Fixture f("nexport-class");
    MaterialTestLibrary lib("nexport-class-library");
    MaterialInfo info = makeMaterialOnDisk(lib.paths, "red_brick", "Red brick");
    info.materialClass = MaterialClass::Metal; // a class its words would never give
    requireOk(lib.catalog->indexMaterial(info));
    lib.catalog.reset();
    f.scene.materials[0].library = "red_brick";
    f.scene.materials[1].surface = "Paving";
    requireOk(writeGlb(f.scene, buildFolder(f.dir.path()) / std::string(kBuildGlbFileName)));
    for (const ExportProfile profile : {ExportProfile::Plain, ExportProfile::Unreal}) {
        ExportRequest r = f.request();
        r.library = lib.paths;
        r.settings.profile = profile;
        r.settings.force = true;
        if (profile == ExportProfile::Unreal) r.outputFolder = buildFolder(f.dir.path()) / "links" / "unreal" / "out";
        const ExportReport report = runExport(r);
        requireOk(report.status);
        std::ifstream in(report.materialsFile, std::ios::binary);
        const nlohmann::json file = nlohmann::json::parse(in);
        std::map<std::string, std::string> classes;
        for (const nlohmann::json& m : file.at("materials")) classes[m.at("key").get<std::string>()] = m.at("class").get<std::string>();
        CHECK(classes.at("brick_red") == "metal");
        CHECK(classes.at("white_trim") == "stone");
        CHECK(file.at("classes")[0] == nlohmann::json{{"id", "metal"}, {"name", "Metal"}});
        CHECK(file.at("classes")[1] == nlohmann::json{{"id", "stone"}, {"name", "Stone"}});
    }
}

TEST_CASE("a native link export gives only one light of a room a shadow", "[core][native][export][lights]") {
    Fixture f("nexport-lights");
    f.project = splitHouseProject();
    f.project.settings.name = "Sample";
    Floor& floor = f.project.plan.floors[0];
    Room room;
    room.id = "r1";
    room.walls = {"w1", "w7", "w5", "w6"};
    floor.rooms = {room};
    for (int i = 0; i < 4; ++i) {
        LightMarker marker;
        marker.id = "l" + std::to_string(i + 1);
        marker.room = "r1";
        marker.x = 0.8 + 0.5 * i;
        marker.y = 2.0;
        marker.z = 2.4;
        floor.lights.push_back(marker);
    }
    ExportRequest r = f.request();
    r.settings.profile = ExportProfile::Unreal;
    r.settings.force = true;
    r.lightRules.unreal = true;
    r.outputFolder = buildFolder(f.dir.path()) / "links" / "unreal" / "out";
    const ExportReport report = runExport(r);
    requireOk(report.status);
    std::ifstream file(report.assemblyFile, std::ios::binary);
    const nlohmann::json assembly = nlohmann::json::parse(file);
    int lights = 0;
    int shadowed = 0;
    for (const nlohmann::json& c : assembly.at("components")) {
        if (c.value("kind", std::string()) != "light") continue;
        ++lights;
        if (c.value("cast_shadows", true)) ++shadowed;
        CHECK(c.value("radius", 0.0) > 0.0);
    }
    CHECK(lights == 4);
    CHECK(shadowed == 1);
    CHECK(assembly.value("shadow_overlap", -1) == 1);
}

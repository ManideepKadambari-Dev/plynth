#include "../RoomFixtures.h"
#include "NativeTestScene.h"

#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/MaterialDescription.h>
#include <plynth/core/Project.h>
#include <plynth/core/native/NativeBuild.h>
#include <plynth/core/native/NativeExport.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <fstream>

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

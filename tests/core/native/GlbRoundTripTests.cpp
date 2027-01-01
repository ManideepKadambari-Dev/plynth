#include "NativeTestScene.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <iterator>
#include <set>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

std::vector<std::byte> readBytes(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    const std::vector<char> raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::vector<std::byte> out(raw.size());
    std::memcpy(out.data(), raw.data(), raw.size());
    return out;
}

}

TEST_CASE("a scene written to a GLB and read back is equal", "[core][native][glb]") {
    TempDir dir("glb-round");
    const NativeScene scene = sampleScene(dir.path());
    const fs::path file = dir.path() / "building.glb";
    requireOk(writeGlb(scene, file));
    const GlbRead read = readGlb(file);
    requireOk(read.status);
    REQUIRE(read.scene.meshes.size() == scene.meshes.size());
    REQUIRE(read.scene.instances.size() == scene.instances.size());
    CHECK(read.scene.meshes == scene.meshes);
    CHECK(read.scene.materials == scene.materials);
    CHECK(read.scene.instances == scene.instances);
    CHECK(read.scene.floors == scene.floors);
    CHECK(read.scene.tags == scene.tags);
    CHECK(read.scene.building == scene.building);
}

TEST_CASE("a mesh placed more than once is written once", "[core][native][glb]") {
    TempDir dir("glb-once");
    const NativeScene scene = sampleScene(dir.path());
    const GlbBytes bytes = writeGlbToMemory(scene);
    requireOk(bytes.status);
    const nlohmann::json json = glbJson(bytes.bytes);
    CHECK(json["meshes"].size() == 2);
    CHECK(json["nodes"].size() == 3);
    std::size_t withMesh0 = 0;
    for (const auto& node : json["nodes"]) withMesh0 += node["mesh"] == 0 ? 1 : 0;
    CHECK(withMesh0 == 2);
}

TEST_CASE("axes are written as glTF's and read back as Plynth's", "[core][native][glb]") {
    NativeScene scene;
    scene.building = "Axes";
    NativeMesh mesh = cubeMesh("m");
    mesh.positions[0] = Float3{1.0f, 2.0f, 3.0f};
    setMeshHash(mesh);
    NativeInstance inst;
    inst.mesh = addSceneMesh(scene, mesh);
    inst.object = "axes";
    inst.kind = "item";
    inst.group = "props";
    scene.instances.push_back(inst);
    const GlbBytes bytes = writeGlbToMemory(scene);
    requireOk(bytes.status);
    const nlohmann::json json = glbJson(bytes.bytes);
    CHECK(json["accessors"][0]["min"][1].get<float>() == Catch::Approx(0.0f));
    const GlbRead read = readGlbFromMemory(bytes.bytes, {});
    requireOk(read.status);
    CHECK(read.scene.meshes[0].positions[0] == Float3{1.0f, 2.0f, 3.0f});
}

TEST_CASE("the streams of a mesh file lie where the list says", "[core][native][glb]") {
    TempDir dir("glb-streams");
    const NativeMesh mesh = cubeMesh("SM_Cube");
    const fs::path file = dir.path() / "mesh.glb";
    const GlbMeshFile written = writeMeshGlb(mesh, file);
    requireOk(written.status);
    const std::vector<std::byte> bytes = readBytes(file);
    bool position = false;
    bool index = false;
    bool hull = false;
    for (const GlbStream& s : written.streams) {
        REQUIRE(s.offset + s.length <= bytes.size());
        REQUIRE(s.offset % 4 == 0);
        if (s.name == "position") {
            position = true;
            CHECK(s.count == mesh.positions.size());
            CHECK(s.type == "f32x3");
            std::vector<float> floats(mesh.positions.size() * 3);
            std::memcpy(floats.data(), bytes.data() + s.offset, s.length);
            for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
                CHECK(floats[i * 3] == mesh.positions[i].x);
                CHECK(floats[i * 3 + 1] == mesh.positions[i].z);
                CHECK(floats[i * 3 + 2] == -mesh.positions[i].y);
            }
        } else if (s.name == "index") {
            index = true;
            std::vector<std::uint32_t> indices(mesh.indices.size());
            std::memcpy(indices.data(), bytes.data() + s.offset, s.length);
            CHECK(indices == mesh.indices);
        } else if (s.name == "hull_0") {
            hull = true;
            CHECK(s.count == 4);
        }
    }
    CHECK(position);
    CHECK(index);
    CHECK(hull);
}

TEST_CASE("levels of detail and hulls survive a round trip", "[core][native][glb]") {
    TempDir dir("glb-lods");
    NativeScene scene;
    scene.building = "Lods";
    NativeMesh mesh = cubeMesh("m");
    NativeLod lod;
    lod.indices = {0, 1, 5, 0, 5, 4};
    lod.submeshes = {NativeSubmesh{0, 6, "wall"}};
    lod.error = 0.05f;
    mesh.lods.push_back(lod);
    setMeshHash(mesh);
    scene.materials = {plainMaterial("a", "wall"), plainMaterial("b", "trim")};
    NativeInstance inst;
    inst.mesh = addSceneMesh(scene, mesh);
    inst.object = "lod";
    inst.kind = "item";
    inst.group = "props";
    scene.instances.push_back(inst);
    GlbWriteOptions options;
    options.lods = true;
    options.collision = true;
    const fs::path file = dir.path() / "lods.glb";
    requireOk(writeGlb(scene, file, options));
    const GlbRead read = readGlb(file);
    requireOk(read.status);
    REQUIRE(read.scene.meshes.size() == 1);
    CHECK(read.scene.meshes[0].lods == mesh.lods);
    CHECK(read.scene.meshes[0].hulls == mesh.hulls);
    CHECK(read.scene.instances.size() == 1);

    GlbReadOptions skip;
    skip.lods = false;
    const GlbRead without = readGlb(file, skip);
    requireOk(without.status);
    CHECK(without.scene.meshes[0].lods.empty());
}

TEST_CASE("instancing writes one node for a repeated mesh and reads back every copy", "[core][native][glb]") {
    TempDir dir("glb-gpu");
    NativeScene scene = sampleScene(dir.path());
    GlbWriteOptions options;
    options.gpuInstancing = true;
    const GlbBytes bytes = writeGlbToMemory(scene, options);
    requireOk(bytes.status);
    CHECK(glbJson(bytes.bytes)["nodes"].size() == 2);
    const GlbRead read = readGlbFromMemory(bytes.bytes, dir.path());
    requireOk(read.status);
    REQUIRE(read.scene.instances.size() == 3);
    std::size_t moved = 0;
    for (const NativeInstance& inst : read.scene.instances) {
        if (inst.object == "f1_w1_Wall") {
            CHECK(inst.transform[12] == Catch::Approx(3.5));
            CHECK(inst.transform[13] == Catch::Approx(-1.25));
            ++moved;
        }
    }
    CHECK(moved == 1);
}

TEST_CASE("a bad scene or file is refused", "[core][native][glb]") {
    TempDir dir("glb-bad");
    NativeScene scene = sampleScene(dir.path());
    scene.instances[0].mesh = 99;
    CHECK(writeGlb(scene, dir.path() / "bad.glb").code == ErrorCode::InvalidValue);
    CHECK(readGlb(dir.path() / "missing.glb").status.code == ErrorCode::NotFound);
    {
        std::ofstream out(dir.path() / "junk.glb", std::ios::binary);
        out << "this is not a glTF file at all";
    }
    CHECK(readGlb(dir.path() / "junk.glb").status.code == ErrorCode::BadFile);
}

TEST_CASE("a GLB without Plynth extras reads as items in the props group", "[core][native][glb]") {
    TempDir dir("glb-plain");
    const NativeScene scene = sampleScene(dir.path());
    GlbWriteOptions options;
    options.extras = false;
    const fs::path file = dir.path() / "plain.glb";
    requireOk(writeGlb(scene, file, options));
    const GlbRead read = readGlb(file);
    requireOk(read.status);
    REQUIRE(read.scene.instances.size() == 3);
    for (const NativeInstance& inst : read.scene.instances) {
        CHECK(inst.kind == "item");
        CHECK(inst.group == "props");
        CHECK(inst.floor.empty());
    }
    CHECK(read.scene.meshes[0].positions == scene.meshes[0].positions);
}

TEST_CASE("the sun and sky and the lights and markers survive a GLB round trip", "[core][native][glb]") {
    TempDir dir("glb-lighting");
    NativeScene scene = sampleScene(dir.path());
    NativeLighting lighting;
    lighting.sun = NativeSun{{0.2, -0.3, -0.9}, 3.5, 140.0, 55.0};
    lighting.sky = NativeSky{0.8, {0.1, 0.2, 0.9}, {0.7, 0.75, 0.8}};
    scene.lighting = lighting;
    AssemblyComponent lamp;
    lamp.name = "Lamp_1";
    lamp.kind = AssemblyComponentKind::Light;
    lamp.group = "props";
    lamp.intensityLm = 800.0;
    scene.others.push_back(lamp);
    const fs::path file = dir.path() / "building.glb";
    requireOk(writeGlb(scene, file));
    const GlbRead read = readGlb(file);
    requireOk(read.status);
    REQUIRE(read.scene.lighting.has_value());
    CHECK(read.scene.lighting == scene.lighting);
    CHECK(read.scene.others == scene.others);
    CHECK(read.scene.glow == scene.glow);

    NativeScene plain = sampleScene(dir.path());
    requireOk(writeGlb(plain, file));
    const GlbRead again = readGlb(file);
    requireOk(again.status);
    CHECK_FALSE(again.scene.lighting.has_value());
}

TEST_CASE("a plain GLB keeps the metallic roughness and occlusion maps in their glTF slots", "[core][native][glb]") {
    TempDir dir("glb-plain-maps");
    NativeScene scene = sampleScene(dir.path());
    NativeMaterial& wall = scene.materials[0];
    REQUIRE(!wall.textures.empty());
    for (const char* role : {"metallic_roughness", "occlusion"}) {
        LibraryTexture t = wall.textures[0];
        t.role = role;
        t.colourSpace = "linear";
        t.file = (dir.path() / "tex" / (std::string(role) + ".png")).lexically_normal();
        std::ofstream(t.file, std::ios::binary) << "not really a picture";
        wall.textures.push_back(t);
    }
    GlbWriteOptions options;
    options.extras = false;
    options.embedTextures = false;
    const fs::path file = dir.path() / "plain.glb";
    requireOk(writeGlb(scene, file, options));
    const GlbRead read = readGlb(file);
    requireOk(read.status);
    std::set<std::string> roles;
    for (const NativeMaterial& m : read.scene.materials) {
        for (const LibraryTexture& t : m.textures) roles.insert(t.role);
    }
    CHECK(roles.count("metallic_roughness") == 1);
    CHECK(roles.count("occlusion") == 1);
}

TEST_CASE("kinds in skipKinds are left out of the read", "[core][native][glb]") {
    TempDir dir("glb-skip");
    NativeScene scene;
    scene.building = "Skip";
    const std::size_t shell = addSceneMesh(scene, cubeMesh("SM_Shell", 2.0f));
    const std::size_t prop = addSceneMesh(scene, cubeMesh("SM_Prop", 1.0f));
    NativeInstance wall;
    wall.mesh = shell;
    wall.object = "f1_w1_Wall";
    wall.kind = "wall";
    wall.group = "shell";
    NativeInstance item;
    item.mesh = prop;
    item.object = "sofa";
    item.kind = "item";
    item.group = "props";
    scene.instances = {wall, item};
    const fs::path file = dir.path() / "building.glb";
    requireOk(writeGlb(scene, file));

    GlbReadOptions options;
    options.skipKinds = {"item"};
    const GlbRead read = readGlb(file, options);
    requireOk(read.status);
    REQUIRE(read.scene.instances.size() == 1);
    CHECK(read.scene.instances[0].kind == "wall");
    CHECK(read.scene.meshes.size() == 1);
}

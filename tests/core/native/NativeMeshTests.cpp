#include <plynth/core/native/BuildEngine.h>
#include <plynth/core/native/NativeMesh.h>
#include <plynth/core/native/NativeScene.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace plynth;
using Catch::Approx;

namespace {

// A single triangle mesh in one slot.
NativeMesh triangle(const std::string& name, float z = 0.0f)
{
    NativeMesh mesh;
    mesh.name = name;
    mesh.positions = {{0, 0, z}, {1, 0, z}, {0, 1, z}};
    mesh.normals = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}};
    mesh.uvs = {{{0, 0}, {1, 0}, {0, 1}}};
    mesh.indices = {0, 1, 2};
    mesh.submeshes = {{0, 3, "Wall"}};
    return mesh;
}

}

TEST_CASE("engine names round trip and have labels", "[core][native]") {
    CHECK(buildEngineName(BuildEngine::Blender) == "blender");
    CHECK(buildEngineName(BuildEngine::Native) == "native");
    CHECK(buildEngineFromName("native") == BuildEngine::Native);
    CHECK(buildEngineFromName("blender") == BuildEngine::Blender);
    CHECK_FALSE(buildEngineFromName("cycles").has_value());
    CHECK(buildEngineLabel(BuildEngine::Native) == "Native (preview)");
    CHECK(buildEngineLabel(BuildEngine::Blender) == "Blender");
    CHECK(kDefaultBuildEngine == BuildEngine::Blender);
}

TEST_CASE("a mesh hash is 40 hex digits, ignores the name and follows the data", "[core][native]") {
    NativeMesh a = triangle("SM_A");
    NativeMesh b = triangle("SM_B");
    setMeshHash(a);
    setMeshHash(b);
    CHECK(a.hash.size() == 40);
    CHECK(a.hash == b.hash);
    CHECK(a.hash == meshContentHash(a));

    NativeMesh moved = triangle("SM_A", 0.5f);
    setMeshHash(moved);
    CHECK(moved.hash != a.hash);

    NativeMesh otherSlot = triangle("SM_A");
    otherSlot.submeshes[0].slot = "Roof";
    setMeshHash(otherSlot);
    CHECK(otherSlot.hash != a.hash);

    NativeMesh translucent = triangle("SM_A");
    translucent.translucent = true;
    setMeshHash(translucent);
    CHECK(translucent.hash != a.hash);
}

TEST_CASE("setMeshHash works out the bounds", "[core][native]") {
    NativeMesh mesh = triangle("SM_A", 2.0f);
    setMeshHash(mesh);
    CHECK(mesh.boundsMin == (Float3{0, 0, 2}));
    CHECK(mesh.boundsMax == (Float3{1, 1, 2}));
    NativeMesh empty;
    setMeshHash(empty);
    CHECK(empty.boundsMin == Float3());
    CHECK(empty.hash.size() == 40);
}

TEST_CASE("triangle counts and slot names follow the submeshes", "[core][native]") {
    NativeMesh mesh = triangle("SM_A");
    mesh.positions.push_back({1, 1, 0});
    mesh.normals.push_back({0, 0, 1});
    mesh.uvs[0].push_back({1, 1});
    mesh.indices = {0, 1, 2, 2, 1, 3};
    mesh.submeshes = {{0, 3, "Wall"}, {3, 3, "Roof"}};
    CHECK(meshTriangles(mesh) == 2);
    const std::vector<std::string> names = meshSlotNames(mesh);
    REQUIRE(names.size() == 2);
    CHECK(names[0] == "Wall");
    CHECK(names[1] == "Roof");
}

TEST_CASE("addSceneMesh keeps one mesh for equal hashes", "[core][native]") {
    NativeScene scene;
    NativeMesh a = triangle("SM_A");
    NativeMesh b = triangle("SM_B");
    setMeshHash(a);
    setMeshHash(b);
    const std::size_t first = addSceneMesh(scene, a);
    const std::size_t second = addSceneMesh(scene, b);
    CHECK(first == second);
    CHECK(scene.meshes.size() == 1);
    CHECK(findSceneMesh(scene, a.hash) == first);
    CHECK_FALSE(findSceneMesh(scene, "0000").has_value());
}

TEST_CASE("nativeMatrix scales, turns and places", "[core][native]") {
    AssemblyTransform t;
    t.location = {1.0, 2.0, 3.0};
    t.rotationZDegrees = 90.0;
    t.scale = {2.0, 2.0, 2.0};
    const NativeMatrix m = nativeMatrix(t);
    CHECK(m[12] == Approx(1.0));
    CHECK(m[13] == Approx(2.0));
    CHECK(m[14] == Approx(3.0));
    // The x axis column turns to +y and is doubled.
    CHECK(m[0] == Approx(0.0).margin(1e-12));
    CHECK(m[1] == Approx(2.0));
    CHECK(m[10] == Approx(2.0));
    CHECK(m[15] == Approx(1.0));
}

TEST_CASE("a scene becomes an assembly with one mesh component for a mesh placed once and an instanced one for more", "[core][native]") {
    NativeScene scene;
    scene.building = "Flat";
    NativeMesh wall = triangle("SM_Flat_f1_Walls");
    NativeMesh column = triangle("SM_Flat_c1", 1.0f);
    setMeshHash(wall);
    setMeshHash(column);
    const std::size_t w = addSceneMesh(scene, wall);
    const std::size_t c = addSceneMesh(scene, column);
    NativeInstance walls;
    walls.mesh = w;
    walls.object = "f1_Walls";
    walls.kind = "walls";
    walls.group = "shell";
    scene.instances.push_back(walls);
    for (int i = 0; i < 3; ++i) {
        NativeInstance col;
        col.mesh = c;
        col.object = "f1_c" + std::to_string(i);
        col.kind = "column";
        col.group = "props";
        col.transform[12] = i * 2.0;
        scene.instances.push_back(col);
    }
    const ExportAssembly assembly = nativeSceneToAssembly(scene, [](const NativeMesh& m) { return "Meshes/" + m.name + ".glb"; });
    CHECK(assembly.building == "Flat");
    REQUIRE(assembly.meshes.size() == 2);
    REQUIRE(assembly.components.size() == 2);
    CHECK(assembly.components[0].kind == AssemblyComponentKind::Mesh);
    CHECK(assembly.components[0].group == "shell");
    CHECK(assembly.components[1].kind == AssemblyComponentKind::Instanced);
    REQUIRE(assembly.components[1].instances.size() == 3);
    CHECK(assembly.components[1].instances[2].transform.location.x == Approx(4.0));
    CHECK(sceneTriangles(scene) == 4);
    CHECK(assembly.meshes[0].hash.size() == 40);
}

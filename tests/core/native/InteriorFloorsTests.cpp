#include "NativeTestScene.h"
#include "StepTestSupport.h"

#include "native/steps/BuildingGlass.h"
#include "native/steps/ExportState.h"
#include "native/steps/InteriorFloors.h"
#include "native/steps/JoinMeshes.h"

#include <plynth/core/ExportAssembly.h>
#include <plynth/core/native/NativeChecks.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <set>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;

namespace {

// A tower of floors 3 m high with the ids f1, f2 and so on.
NativeScene towerOf(int floors)
{
    NativeScene scene;
    scene.building = "Tower";
    for (int i = 0; i < floors; ++i) scene.floors.push_back(NativeFloor{"f" + std::to_string(i + 1), "Floor", i * 3.0, i * 3.0 + 2.8});
    for (const char* key : {"Paint", "Oak", "Trim"}) scene.materials.push_back(plainMaterial(key, key));
    NativeMaterial glass = plainMaterial("Glass", "Glass");
    glass.alpha = NativeAlpha::Blend;
    scene.materials.push_back(glass);
    return scene;
}

// A box of a slot placed with its corner at a point.
NativeInstance& add(NativeScene& scene, const std::string& object, const std::string& kind, const std::string& group, const std::string& slot, Vec3 at,
                    Vec3 size, const std::string& floor)
{
    NativeMesh mesh = boxMesh({0, 0, 0}, size, slot);
    mesh.name = "SM_Tower_" + object;
    mesh.collision = AssemblyCollision::Box;
    setMeshHash(mesh);
    NativeInstance inst;
    inst.mesh = addSceneMesh(scene, std::move(mesh));
    inst.object = object;
    inst.kind = kind;
    inst.id = object;
    inst.floor = floor;
    inst.group = group;
    inst.interior = group == "shell_inside";
    inst.transform[12] = at.x;
    inst.transform[13] = at.y;
    inst.transform[14] = at.z;
    scene.instances.push_back(std::move(inst));
    return scene.instances.back();
}

const NativeInstance* named(const NativeScene& scene, const std::string& object)
{
    for (const NativeInstance& inst : scene.instances) {
        if (inst.object == object) return &inst;
    }
    return nullptr;
}

// The floor tag of a placement by its object name; fails the test when it is not there.
std::string tagOf(const NativeScene& scene, const std::string& object)
{
    const NativeInstance* inst = named(scene, object);
    INFO(object);
    REQUIRE(inst != nullptr);
    return nativefloors::floorTagOf(*inst);
}

// A hole from (2, 2) to (4, 5) as the floors f1 and f2 look into it.
nativefloors::Shafts stairHole()
{
    const std::vector<std::array<Vec2, 2>> edges = {
        {Vec2{2, 2}, Vec2{4, 2}}, {Vec2{4, 2}, Vec2{4, 5}}, {Vec2{4, 5}, Vec2{2, 5}}, {Vec2{2, 5}, Vec2{2, 2}}};
    return {{"f1", edges}, {"f2", edges}};
}

}

TEST_CASE("everything inside that stays on one floor is tagged with it, and the rest is left alone", "[core][native][floors]") {
    NativeScene scene = towerOf(4);
    add(scene, "f1_Walls", "walls", "shell_outside", "Paint", {0, 0, 0}, {8, 0.2, 3}, "f1");
    add(scene, "f1_Walls_Inside", "walls", "shell_inside", "Paint", {0, 0.2, 0}, {8, 0.01, 3}, "f1");
    add(scene, "f2_Walls_Inside", "walls", "shell_inside", "Paint", {0, 0.2, 3}, {8, 0.01, 3}, "f2");
    add(scene, "f4_Attic_Inside", "ceiling", "shell_inside", "Paint", {0, 0.2, 12}, {8, 6, 4}, "f4");
    add(scene, "f1_s1_Stair", "stair", "shell_inside", "Oak", {2, 2, 0}, {1, 3, 2.9}, "f1");
    add(scene, "f1_Chimney", "chimney", "props", "Paint", {6, 1, 0}, {1, 1, 12}, "f1").tags = {"Plynth.Part"};
    add(scene, "f2_Chair", "item", "props", "Oak", {6, 3, 3}, {0.5, 0.5, 1}, "f2").tags = {"Plynth.Library"};
    add(scene, "f2_Flag", "item", "props", "Oak", {6, -1, 3}, {0.5, 0.5, 1}, "f2").tags = {"Plynth.Library", "Plynth.Outside"};
    add(scene, "f2_Door", "door", "openings", "Oak", {5, 3, 3}, {0.9, 0.05, 2}, "f2").tags = {"Plynth.Inside"};
    add(scene, "Path", "site", "shell_inside", "Oak", {0, -5, 0}, {1, 1, 0.1}, "");

    nativefloors::tagFloors(scene, {});

    CHECK(tagOf(scene, "f1_Walls") == "");
    CHECK(tagOf(scene, "f1_Walls_Inside") == "Plynth.Floor:f1");
    CHECK(tagOf(scene, "f2_Walls_Inside") == "Plynth.Floor:f2");
    CHECK(tagOf(scene, "f4_Attic_Inside") == "Plynth.Floor:f4");
    CHECK(tagOf(scene, "f1_s1_Stair") == "");
    CHECK(tagOf(scene, "f1_Chimney") == "");
    CHECK(tagOf(scene, "f2_Chair") == "Plynth.Floor:f2");
    CHECK(tagOf(scene, "f2_Flag") == "");
    CHECK(tagOf(scene, "f2_Door") == "Plynth.Floor:f2");
    CHECK(tagOf(scene, "Path") == "");
}

TEST_CASE("a building that was not cut into halves gets no floor tags", "[core][native][floors]") {
    NativeScene scene = towerOf(4);
    add(scene, "f1_Walls", "walls", "shell", "Paint", {0, 0, 0}, {8, 0.2, 3}, "f1");
    add(scene, "f2_Chair", "item", "props", "Oak", {6, 3, 3}, {0.5, 0.5, 1}, "f2").tags = {"Plynth.Library"};
    nativefloors::tagFloors(scene, {});
    CHECK_FALSE(nativefloors::floorsApart(scene));
}

TEST_CASE("a very tall building has a few floors in each part", "[core][native][floors]") {
    NativeScene scene = towerOf(45);
    for (int i = 0; i < 45; ++i) {
        const std::string id = "f" + std::to_string(i + 1);
        add(scene, id + "_Floor", "floor", "shell_inside", "Oak", {0, 0, i * 3.0}, {8, 6, 0.02}, id);
    }
    nativefloors::tagFloors(scene, {});
    std::set<std::string> tags;
    for (const NativeInstance& inst : scene.instances) tags.insert(nativefloors::floorTagOf(inst));
    CHECK(tags.size() == 15);
    CHECK(tagOf(scene, "f1_Floor") == "Plynth.Floor:f1_f3");
    CHECK(tagOf(scene, "f3_Floor") == "Plynth.Floor:f1_f3");
    CHECK(tagOf(scene, "f4_Floor") == "Plynth.Floor:f4_f6");
    const nativefloors::FloorParts parts(scene.floors);
    CHECK(parts.placeOf("Plynth.Floor:f4_f6") == 1);
    CHECK(parts.placeOf("") == 15);
}

TEST_CASE("the walls of a shaft and what stands at its edge stay with the building", "[core][native][floors]") {
    NativeScene scene = towerOf(4);
    // One mesh of a floor's inside walls: the wall beside the hole and one far from it.
    NativeMesh walls = boxMesh({1.8, 2.0, 0.0}, {1.9, 5.0, 2.8}, "Paint");
    const NativeMesh distant = boxMesh({9.0, 2.0, 0.0}, {9.1, 5.0, 2.8}, "Oak");
    const auto base = static_cast<std::uint32_t>(walls.positions.size());
    const auto first = static_cast<std::uint32_t>(walls.indices.size());
    walls.positions.insert(walls.positions.end(), distant.positions.begin(), distant.positions.end());
    walls.normals.insert(walls.normals.end(), distant.normals.begin(), distant.normals.end());
    for (std::size_t s = 0; s < walls.uvs.size(); ++s) walls.uvs[s].insert(walls.uvs[s].end(), distant.uvs[s].begin(), distant.uvs[s].end());
    for (const std::uint32_t i : distant.indices) walls.indices.push_back(base + i);
    walls.submeshes.push_back(NativeSubmesh{first, static_cast<std::uint32_t>(distant.indices.size()), "Oak"});
    walls.name = "SM_Tower_f1_Walls_Inside";
    setMeshHash(walls);
    NativeInstance inst;
    inst.mesh = addSceneMesh(scene, std::move(walls));
    inst.object = "f1_Walls_Inside";
    inst.kind = "walls";
    inst.floor = "f1";
    inst.group = "shell_inside";
    scene.instances.push_back(inst);
    add(scene, "f2_Rail", "railing", "props", "Oak", {2.5, 1.9, 3}, {1, 0.05, 1}, "f2").tags = {"Plynth.Part"};
    add(scene, "f3_Rail", "railing", "props", "Oak", {2.5, 1.9, 6}, {1, 0.05, 1}, "f3").tags = {"Plynth.Part"};
    const long long before = sceneTriangles(scene);

    nativefloors::tagFloors(scene, stairHole());

    CHECK(tagOf(scene, "f1_Walls_Inside") == "Plynth.Floor:f1");
    CHECK(tagOf(scene, "f1_Walls_Inside_Through") == "");
    CHECK(named(scene, "f1_Walls_Inside_Through")->group == "shell_inside");
    CHECK(sceneTriangles(scene) == before);
    // The four upright sides of the wall beside the hole.
    const NativeMesh& shaft = scene.meshes[named(scene, "f1_Walls_Inside_Through")->mesh];
    CHECK(shaft.indices.size() == 8 * 3);
    CHECK(std::all_of(shaft.positions.begin(), shaft.positions.end(), [](const Float3& p) { return p.x < 2.0f; }));
    CHECK(tagOf(scene, "f2_Rail") == "");
    CHECK(tagOf(scene, "f3_Rail") == "Plynth.Floor:f3");
}

TEST_CASE("the faces of a shaft need no collision of their own while their floor holds it", "[core][native][floors]") {
    NativeScene scene = towerOf(4);
    add(scene, "f1_Floors_Inside", "floor", "shell_inside", "Oak", {0, 0, 0}, {8, 6, 0.02}, "f1").id = "f1";
    add(scene, "f1_Floors_Through_Inside", "floor", "shell_inside", "Oak", {2, 2, 0}, {2, 3, 0.02}, "f1").id = "f1";
    scene.meshes[scene.instances.back().mesh].collision = AssemblyCollision::None;
    const auto collision = [&] {
        for (const QualityCheckResult& result : runNativeQualityChecks(scene)) {
            if (result.id == "collision") return result.status;
        }
        return QualityStatus::Skipped;
    };
    CHECK(collision() == QualityStatus::Fail);
    scene.instances.front().tags = {"Plynth.Floor:f1"};
    CHECK(collision() == QualityStatus::Pass);
}

TEST_CASE("joined meshes keep the floors apart, and what runs through them has a name of its own", "[core][native][floors][join]") {
    NativeScene scene = towerOf(4);
    add(scene, "f1_Walls_Inside", "walls", "shell_inside", "Paint", {0, 0.2, 0}, {8, 0.01, 3}, "f1").tags = {"Plynth.Floor:f1"};
    add(scene, "f1_Walls_Inside_Through", "walls", "shell_inside", "Paint", {2, 2, 0}, {2, 0.01, 3}, "f1");
    add(scene, "f2_Walls_Inside", "walls", "shell_inside", "Paint", {0, 0.2, 3}, {8, 0.01, 3}, "f2").tags = {"Plynth.Floor:f2"};
    nativejoin::joinShell(scene, true, 64);
    CHECK(tagOf(scene, "Tower_f1_Walls_Inside") == "Plynth.Floor:f1");
    CHECK(tagOf(scene, "Tower_f2_Walls_Inside") == "Plynth.Floor:f2");
    CHECK(tagOf(scene, "Tower_f1_Walls_Through_Inside") == "");
}

TEST_CASE("each floor has glass of its own on both sides", "[core][native][floors][glass]") {
    NativeScene scene = towerOf(4);
    for (const std::string id : {"f1", "f2"}) {
        const double z = id == "f1" ? 0.0 : 3.0;
        add(scene, id + "_Walls", "walls", "shell_outside", "Paint", {0, 0, z}, {8, 0.2, 2.8}, id);
        add(scene, id + "_Walls_Inside", "walls", "shell_inside", "Paint", {0, 0.2, z}, {8, 0.01, 2.8}, id);
        add(scene, id + "_Window", "window", "openings", "Glass", {2, 0, z + 1}, {1, 0.02, 1}, id);
    }
    add(scene, "Curtain", "window", "openings", "Glass", {4, 0, 0}, {1, 0.02, 11}, "f1");
    nativefloors::tagFloors(scene, {});
    const nativefar::RoomTable rooms = nativefar::roomTableOf(scene);
    nativeglass::joinBuildingGlass(scene, rooms);
    // The glass over several floors comes first and belongs to none.
    CHECK(tagOf(scene, "Tower_Glass") == "");
    CHECK(tagOf(scene, "Tower_Glass_2") == "Plynth.Floor:f1");
    CHECK(tagOf(scene, "Tower_Glass_3") == "Plynth.Floor:f2");
    CHECK(named(scene, "Tower_Glass_2")->group == "shell_outside");
}

TEST_CASE("repeated furniture becomes one component for each floor", "[core][native][floors]") {
    NativeScene scene = towerOf(4);
    NativeInstance chair = add(scene, "f1_Chair", "item", "props", "Oak", {1, 1, 0}, {0.5, 0.5, 1}, "f1");
    chair.tags = {"Plynth.Library", "Plynth.Floor:f1"};
    chair.library = NativeLibrarySource{"chair", "", "0123456789abcdef"};
    scene.instances.clear();
    for (const double x : {1.0, 2.0}) {
        chair.transform[12] = x;
        scene.instances.push_back(chair);
    }
    chair.floor = "f2";
    chair.tags.back() = "Plynth.Floor:f2";
    chair.transform[14] = 3.0;
    scene.instances.push_back(chair);
    const ExportAssembly assembly = nativeSceneToAssembly(scene, {});
    REQUIRE(assembly.components.size() == 2);
    CHECK(assembly.meshes.size() == 1);
    for (const AssemblyComponent& c : assembly.components) {
        const std::string floor = std::find(c.tags.begin(), c.tags.end(), "Plynth.Floor:f1") != c.tags.end() ? "f1" : "f2";
        CHECK(c.name.ends_with("_" + floor));
    }
}

TEST_CASE("the step tags only a link's scene that asks for it", "[core][native][floors][step]") {
    NativeBuildContext context;
    context.scene = towerOf(4);
    add(context.scene, "f1_Walls_Inside", "walls", "shell_inside", "Paint", {0, 0.2, 0}, {8, 0.01, 3}, "f1");
    requireOk(runStep("interior_floors", context, NativePhase::Export));
    CHECK_FALSE(nativefloors::floorsApart(context.scene));
    nativeexport::State state;
    state.link = true;
    const nativeexport::Scope scope(state);
    requireOk(runStep("interior_floors", context, NativePhase::Export));
    CHECK_FALSE(nativefloors::floorsApart(context.scene));
    state.interiorFloors = true;
    requireOk(runStep("interior_floors", context, NativePhase::Export));
    CHECK(tagOf(context.scene, "f1_Walls_Inside") == "Plynth.Floor:f1");
}

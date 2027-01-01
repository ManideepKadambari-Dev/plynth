#include "NativeTestScene.h"
#include "StepTestSupport.h"

#include "native/steps/ExportState.h"
#include "native/steps/JoinMeshes.h"

#include <plynth/core/Build.h>
#include <plynth/core/EngineLink.h>
#include <plynth/core/Export.h>
#include <plynth/core/Project.h>
#include <plynth/core/UnrealLink.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <fstream>
#include <set>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;
using Catch::Approx;

namespace {

NativeMaterial look(const std::string& key, NativeAlpha alpha = NativeAlpha::Opaque)
{
    NativeMaterial m = plainMaterial(key, key);
    m.alpha = alpha;
    return m;
}

// A box of a slot placed with its corner at a point.
NativeInstance& add(NativeScene& scene, const std::string& object, const std::string& kind, const std::string& slot, Vec3 at, Vec3 size,
                    const std::string& floor = "f1")
{
    NativeMesh mesh = boxMesh({0, 0, 0}, size, slot);
    mesh.name = "SM_House_" + object;
    mesh.collision = AssemblyCollision::Box;
    setMeshHash(mesh);
    NativeInstance inst;
    inst.mesh = addSceneMesh(scene, std::move(mesh));
    inst.object = object;
    inst.kind = kind;
    inst.id = object;
    inst.floor = floor;
    inst.group = "shell";
    inst.transform[12] = at.x;
    inst.transform[13] = at.y;
    inst.transform[14] = at.z;
    scene.instances.push_back(std::move(inst));
    return scene.instances.back();
}

NativeScene house()
{
    NativeScene scene;
    scene.building = "House";
    scene.floors = {NativeFloor{"f1", "Ground", 0.0, 3.0}, NativeFloor{"f2", "Upper", 3.0, 6.0}};
    for (const char* key : {"Brick", "Oak", "Plaster", "Tile", "Trim", "Steel", "Paint"}) scene.materials.push_back(look(key));
    scene.materials.push_back(look("Glass", NativeAlpha::Blend));
    return scene;
}

const NativeInstance* named(const NativeScene& scene, const std::string& object)
{
    for (const NativeInstance& inst : scene.instances) {
        if (inst.object == object) return &inst;
    }
    return nullptr;
}

const NativeMesh& meshOf(const NativeScene& scene, const NativeInstance& inst) { return scene.meshes[inst.mesh]; }

}

TEST_CASE("the shell of each floor becomes its walls, floors and ceilings", "[core][native][join]") {
    NativeScene scene = house();
    add(scene, "f1_Walls", "walls", "Brick", {0, 0, 0}, {8, 0.2, 3});
    add(scene, "f1_Slab", "slab", "Plaster", {0, 0, -0.2}, {8, 6, 0.2});
    add(scene, "f1_r1_Floor", "floor", "Oak", {0, 0, 0}, {4, 6, 0.02});
    add(scene, "f1_r2_Floor", "floor", "Tile", {4, 0, 0}, {4, 6, 0.02});
    add(scene, "f1_r1_Ceiling", "ceiling", "Plaster", {0, 0, 2.9}, {4, 6, 0.02});
    add(scene, "f2_Walls", "walls", "Brick", {0, 0, 3}, {8, 0.2, 3}, "f2");
    add(scene, "f2_Roof", "roof", "Tile", {0, 0, 6}, {8, 6, 0.3}, "f2");
    add(scene, "f1_s1_Stair", "stair", "Oak", {1, 1, 0}, {1, 3, 3});
    const long long before = sceneTriangles(scene);

    nativejoin::joinShell(scene, true, 64);

    std::set<std::string> objects;
    for (const NativeInstance& inst : scene.instances) objects.insert(inst.object);
    CHECK(objects == std::set<std::string>{"House_f1_Walls", "House_f1_Floors", "House_f1_Ceilings", "House_f2_Walls", "House_f2_Ceilings", "f1_s1_Stair"});
    CHECK(sceneTriangles(scene) == before);
    CHECK(scene.meshes.size() == 6);
    const NativeInstance* floors = named(scene, "House_f1_Floors");
    REQUIRE(floors != nullptr);
    CHECK(floors->kind == "floor");
    CHECK(floors->group == "shell");
    CHECK(floors->transform == kNativeIdentity);
    const NativeMesh& mesh = meshOf(scene, *floors);
    CHECK(mesh.name == "SM_House_f1_Floors");
    CHECK(mesh.submeshes.size() == 3);
    CHECK(mesh.hulls.size() == 3);
    CHECK(mesh.collision == AssemblyCollision::Ucx);
    CHECK(mesh.boundsMin.z == Approx(-0.2));
    CHECK(mesh.boundsMax.x == Approx(8.0));
    CHECK(named(scene, "House_f2_Walls")->kind == "walls");
}

TEST_CASE("the rooms' side of a building sent in two halves keeps meshes of its own", "[core][native][join]") {
    NativeScene scene = house();
    add(scene, "f1_Walls", "walls", "Brick", {0, 0, 0}, {8, 0.2, 3}).group = "shell_outside";
    NativeInstance& inside = add(scene, "f1_Walls_Inside", "walls", "Paint", {0, 0.2, 0}, {8, 0.01, 3});
    inside.group = "shell_inside";
    NativeInstance& cove = add(scene, "f1_t1_Trim", "trim", "Trim", {0, 0.21, 2.8}, {8, 0.05, 0.1});
    cove.interior = true;
    add(scene, "f1_b1_Band", "band", "Trim", {0, -0.05, 2.8}, {8, 0.05, 0.1});
    nativejoin::joinPartsByFloor(scene);
    nativejoin::joinShell(scene, true, 64);
    REQUIRE(named(scene, "House_f1_Walls") != nullptr);
    CHECK(named(scene, "House_f1_Walls")->group == "shell_outside");
    REQUIRE(named(scene, "House_f1_Walls_Inside") != nullptr);
    CHECK(named(scene, "House_f1_Walls_Inside")->group == "shell_inside");
    REQUIRE(named(scene, "House_Merged_f1_Inside") != nullptr);
    CHECK(named(scene, "House_Merged_f1_Inside")->tags == std::vector<std::string>{"Plynth.Part", "Part.Kind:merged"});
    REQUIRE(named(scene, "House_Merged_f1") != nullptr);
    CHECK(named(scene, "House_Merged_f1")->tags == std::vector<std::string>{"Plynth.Part", "Part.Kind:merged", "Plynth.Outside"});
}

TEST_CASE("which parts join their floor's mesh", "[core][native][join]") {
    using nativejoin::joinsParts;
    CHECK(joinsParts("trim", {20, 0.1, 0.1}, false));
    CHECK(joinsParts("canopy", {3.9, 1, 0.2}, false));
    CHECK_FALSE(joinsParts("canopy", {4.1, 1, 0.2}, false));
    CHECK_FALSE(joinsParts("trim", {1, 1, 1}, true));
    for (const char* kind : {"item", "stair", "gate", "decal", "ceiling_fixture", "walls", "roof", "kit", "glass", ""}) {
        CHECK_FALSE(joinsParts(kind, {1, 1, 1}, false));
    }
}

TEST_CASE("the small parts of a floor join with four materials a mesh and keep their collision", "[core][native][join]") {
    NativeScene scene = house();
    const char* slots[] = {"Brick", "Oak", "Paint", "Steel", "Trim"};
    for (int i = 0; i < 5; ++i) add(scene, "f1_t" + std::to_string(i) + "_Trim", "trim", slots[i], {i * 1.0, 0, 0}, {0.5, 0.1, 0.1});
    add(scene, "f2_t9_Trim", "trim", "Trim", {0, 0, 3}, {0.5, 0.1, 0.1}, "f2");
    NativeInstance& leaf = add(scene, "f1_d1_Door", "door", "Oak", {0, 0, 0}, {0.9, 0.04, 2});
    leaf.opening = NativeOpening{"d1", {}, 90.0, true};
    add(scene, "f1_g1_Pane", "window", "Glass", {0, 0, 1}, {1, 0.01, 1});
    NativeInstance& post = add(scene, "f1_p1_Post", "column", "Steel", {5, 5, 0}, {0.2, 0.2, 3});
    post.library = NativeLibrarySource{"post", "", ""};
    const long long before = sceneTriangles(scene);

    nativejoin::joinPartsByFloor(scene);

    CHECK(sceneTriangles(scene) == before);
    const NativeInstance* first = named(scene, "House_Merged_f1");
    const NativeInstance* second = named(scene, "House_Merged_f1_2");
    REQUIRE(first != nullptr);
    REQUIRE(second != nullptr);
    CHECK(meshSlotNames(meshOf(scene, *first)) == std::vector<std::string>{"Brick", "Oak", "Paint", "Steel"});
    CHECK(meshSlotNames(meshOf(scene, *second)) == std::vector<std::string>{"Trim"});
    CHECK(meshOf(scene, *first).hulls.size() == 4);
    CHECK(meshOf(scene, *second).hulls.size() == 1);
    CHECK(first->group == "props");
    CHECK(named(scene, "House_Merged_f2") != nullptr);
    // What opens, what is glass and what came from the library stay on their own.
    CHECK(named(scene, "f1_d1_Door") != nullptr);
    CHECK(named(scene, "f1_g1_Pane") != nullptr);
    CHECK(named(scene, "f1_p1_Post") != nullptr);
    CHECK(scene.instances.size() == 6);
    CHECK(scene.meshes.size() == 6);
}

TEST_CASE("a joined mesh keeps the baked wear and the material a placement chose", "[core][native][join]") {
    NativeScene scene = house();
    NativeInstance& a = add(scene, "f1_a_Trim", "trim", "Trim", {0, 0, 0}, {0.5, 0.1, 0.1});
    scene.meshes[a.mesh].colours.assign(scene.meshes[a.mesh].positions.size(), Float4{0.25f, 0.75f, 0.5f, 1.0f});
    setMeshHash(scene.meshes[a.mesh]);
    NativeInstance& b = add(scene, "f1_b_Trim", "trim", "Trim", {1, 0, 0}, {0.6, 0.1, 0.1});
    b.materials = {"Oak"};
    nativejoin::joinPartsByFloor(scene);
    const NativeInstance* joined = named(scene, "House_Merged_f1");
    REQUIRE(joined != nullptr);
    const NativeMesh& mesh = meshOf(scene, *joined);
    REQUIRE(mesh.colours.size() == mesh.positions.size());
    CHECK(mesh.colours.front() == Float4{0.25f, 0.75f, 0.5f, 1.0f});
    CHECK(mesh.colours.back() == Float4{1.0f, 0.5f, 1.0f, 1.0f});
    CHECK(meshSlotNames(mesh) == std::vector<std::string>{"Trim", "Oak"});
    CHECK(joined->materials == std::vector<std::string>{"Trim", "Oak"});
}

TEST_CASE("the glass of a placed library asset leaves its mesh and becomes the building's", "[core][native][join]") {
    NativeScene scene = house();
    NativeMaterial brass = look("asset:lamp:Brass");
    brass.slot = "Lamp_Brass";
    NativeMaterial shade = look("asset:lamp:Shade", NativeAlpha::Blend);
    shade.slot = "Lamp_Shade";
    scene.materials.push_back(brass);
    scene.materials.push_back(shade);
    nativekit::Soup soup;
    nativekit::appendMesh(soup, boxMesh({0, 0, 0}, {0.1, 0.1, 1}, "Lamp_Brass"));
    nativekit::appendMesh(soup, boxMesh({0, 0, 1}, {0.3, 0.3, 1.3}, "Lamp_Shade"));
    NativeMesh lamp = soup.take("SM_lamp");
    lamp.translucent = true;
    setMeshHash(lamp);
    const std::size_t mesh = addSceneMesh(scene, lamp);
    for (int i = 0; i < 2; ++i) {
        NativeInstance inst;
        inst.mesh = mesh;
        inst.object = "lamp_i" + std::to_string(i);
        inst.kind = "item";
        inst.group = "props";
        inst.materials = {brass.key, shade.key};
        inst.tags = {"Plynth.Library", "Library.Asset:lamp"};
        inst.library = NativeLibrarySource{"lamp", "", ""};
        inst.transform[12] = i * 2.0;
        scene.instances.push_back(inst);
    }
    nativejoin::cutLibraryGlass(scene);
    REQUIRE(scene.instances.size() == 4);
    const NativeInstance* solid = named(scene, "lamp_i1");
    const NativeInstance* pane = named(scene, "lamp_i1_Glass");
    REQUIRE(solid != nullptr);
    REQUIRE(pane != nullptr);
    CHECK(solid->library.has_value());
    CHECK(solid->materials == std::vector<std::string>{brass.key});
    CHECK(meshSlotNames(meshOf(scene, *solid)) == std::vector<std::string>{"Lamp_Brass"});
    CHECK_FALSE(meshOf(scene, *solid).translucent);
    CHECK_FALSE(pane->library.has_value());
    CHECK(pane->kind == "glass");
    CHECK(pane->materials.empty());
    CHECK(pane->tags == std::vector<std::string>{"Plynth.Part"});
    CHECK(pane->transform[12] == 2.0);
    CHECK(meshSlotNames(meshOf(scene, *pane)) == std::vector<std::string>{"Lamp_Shade"});
    CHECK(meshOf(scene, *pane).translucent);
    CHECK(meshTriangles(meshOf(scene, *solid)) + meshTriangles(meshOf(scene, *pane)) == 24);
}

TEST_CASE("a send with the Unreal link's shaping joins the building, and merge parts off keeps the parts apart", "[core][native][join][export]") {
    TempDir dir("join-send");
    Project project = makeNewProject();
    project.settings.name = "House";
    NativeScene scene = house();
    add(scene, "f1_Walls", "walls", "Brick", {0, 0, 0}, {8, 0.2, 3});
    add(scene, "f1_r1_Floor", "floor", "Oak", {0, 0.5, 0}, {4, 6, 0.02});
    add(scene, "f1_t1_Trim", "trim", "Trim", {0, 1, 1}, {0.5, 0.1, 0.1});
    add(scene, "f1_t2_Trim", "trim", "Trim", {2, 1, 1}, {0.6, 0.1, 0.1});
    fs::create_directories(buildFolder(dir.path()));
    requireOk(writeGlb(scene, buildFolder(dir.path()) / std::string(kBuildGlbFileName)));
    ExportRequest r;
    r.projectFolder = dir.path();
    r.project = project;
    r.settings.profile = ExportProfile::Unreal;
    r.settings.force = true;
    r.settings.shaping = findEngineLink(kUnrealLinkId)->shaping();
    r.outputFolder = buildFolder(dir.path()) / "links" / "unreal" / "out";
    const auto assets = [&] {
        const ExportReport report = runExport(r);
        requireOk(report.status);
        std::ifstream in(report.linkBundleFile, std::ios::binary);
        const nlohmann::json bundle = nlohmann::json::parse(in);
        std::set<std::string> out;
        for (const nlohmann::json& mesh : bundle.at("meshes")) {
            const std::string asset = mesh.at("asset");
            if (asset.find("_Far") != std::string::npos) continue;
            out.insert(asset);
            // Every mesh with UVs has its map for baked light, the joined ones too. The boxes of this scene have no UVs of
            // their own; joining gives them a set.
            std::set<std::string> streams;
            for (const nlohmann::json& stream : mesh.at("streams")) streams.insert(stream.at("name").get<std::string>());
            INFO(asset);
            CHECK(streams.count("uv1") == streams.count("uv0"));
            if (asset == "SM_House_f1_Walls") CHECK(streams.count("uv1") == 1);
        }
        return out;
    };
    CHECK(assets() == std::set<std::string>{"SM_House_f1_Walls", "SM_House_f1_Floors", "SM_House_Merged_f1"});
    r.settings.shaping.mergeParts = false;
    CHECK(assets() == std::set<std::string>{"SM_House_f1_Walls", "SM_House_f1_Floors", "SM_House_f1_t1_Trim", "SM_House_f1_t2_Trim"});
}

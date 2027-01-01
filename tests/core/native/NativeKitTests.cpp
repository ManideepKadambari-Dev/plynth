#include "../BuildFixtures.h"
#include "../SquareFixtures.h"
#include "StepTestSupport.h"

#include "native/steps/ExportState.h"

#include <plynth/core/Build.h>
#include <plynth/core/Kit.h>
#include <plynth/core/commands/DetectionCommands.h>
#include <plynth/core/detection/Detector.h>
#include <plynth/core/detection/GrayImage.h>
#include <plynth/core/native/NativeKit.h>
#include <plynth/core/native/NativeScene.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <future>
#include <map>
#include <set>

using namespace plynth;
using namespace plynth::test;
using Catch::Approx;
namespace fs = std::filesystem;

namespace {

// A square room with a door, on a 0.5 m grid.
Project roomWithDoor()
{
    Project p = squareProjectWithWalls();
    Room r;
    r.id = "r1";
    r.type = "living";
    r.walls = {"w1", "w2", "w3", "w4"};
    p.plan.floors[0].rooms.push_back(r);
    Opening door = doorOn("w1", 2.0);
    door.id = "o1";
    p.plan.floors[0].openings.push_back(door);
    p.settings.gridSize = 0.5;
    clearMaterialDefaults(p);
    return p;
}

ModularKit kitOf(const Project& p, const KitKinds& kinds = {})
{
    return modularKit(p, makeBuildPlan(p, BuildAssetSource{}, sampleMaterialSource()), kinds);
}

// A shell scene with what a kit replaces and what it leaves: the walls and floor of f1, a threshold, a library wall and an item.
NativeScene shellScene(const Project& p)
{
    NativeScene scene;
    scene.building = "House";
    scene.floors.push_back({"f1", "Floor 1", 0.0, 3.0});
    NativeMesh walls = boxMesh({0, 0, 0}, {4, 0.2, 3}, "Exterior_Wall");
    walls.name = "SM_House_f1_Walls";
    setMeshHash(walls);
    NativeMesh floor = boxMesh({0, 0, -0.1}, {4, 4, 0}, "Floor");
    floor.name = "SM_House_r1_Floor";
    setMeshHash(floor);
    NativeMesh sill = boxMesh({1, 0, 0}, {2, 0.2, 0.02}, "Threshold");
    sill.name = "SM_House_f1_Thresholds";
    setMeshHash(sill);
    const auto add = [&](NativeMesh mesh, const std::string& kind, const std::string& id) {
        NativeInstance instance;
        instance.mesh = addSceneMesh(scene, std::move(mesh));
        instance.kind = kind;
        instance.id = id;
        instance.floor = "f1";
        instance.group = "shell";
        scene.instances.push_back(instance);
    };
    add(walls, "walls", "f1");
    add(floor, "floor", "r1");
    add(sill, "thresholds", "f1");
    NativeMaterial exterior;
    exterior.key = "Exterior_Wall";
    exterior.slot = "Exterior_Wall";
    exterior.hash = std::string(40, 'e');
    scene.materials.push_back(exterior);
    (void)p;
    return scene;
}

const KitPiece* pieceOf(const ModularKit& kit, KitPieceKind kind)
{
    for (const KitPiece& piece : kit.pieces) {
        if (piece.kind == kind) return &piece;
    }
    return nullptr;
}

}

TEST_CASE("a kit piece with openings comes out the same while other threads cut pieces too", "[core][native][kit]") {
    const ModularKit kit = kitOf(roomWithDoor());
    const auto cut = std::find_if(kit.pieces.begin(), kit.pieces.end(), [](const KitPiece& piece) { return !piece.openings.empty(); });
    REQUIRE(cut != kit.pieces.end());
    const NativeKitPieceMesh alone = makeKitPieceMesh(*cut, {});
    requireOk(alone.status);
    std::vector<std::future<int>> threads;
    for (int t = 0; t < 4; ++t) {
        threads.push_back(std::async(std::launch::async, [&] {
            int others = 0;
            for (int i = 0; i < 150; ++i) others += makeKitPieceMesh(*cut, {}).mesh.hash == alone.mesh.hash ? 0 : 1;
            return others;
        }));
    }
    for (std::future<int>& thread : threads) CHECK(thread.get() == 0);
}

TEST_CASE("every kit piece becomes a mesh named as the Blender kit names it", "[core][native][kit]") {
    const ModularKit kit = kitOf(roomWithDoor());
    REQUIRE_FALSE(kit.pieces.empty());
    NativeScene scene = shellScene(roomWithDoor());
    const NativeKitAdded added = addKitToScene(scene, kit, {});
    requireOk(added.status);

    CHECK(added.pieces == static_cast<int>(kit.pieces.size()));
    CHECK(added.placements == static_cast<int>(kit.placements.size()));
    std::set<std::string> meshNames;
    for (const NativeMesh& mesh : scene.meshes) {
        meshNames.insert(mesh.name);
        CHECK_FALSE(mesh.hash.empty());
    }
    std::set<std::string> pieceNames;
    for (const KitPiece& piece : kit.pieces) pieceNames.insert(piece.mesh);
    for (const std::string& name : pieceNames) CHECK(meshNames.count(name) == 1);

    std::map<std::string, int> placed;
    for (const NativeInstance& instance : scene.instances) {
        if (instance.kind == "kit") ++placed[instance.id];
    }
    for (const KitPiece& piece : kit.pieces) CHECK(placed[piece.id] == piece.count);
    CHECK(added.covers == std::vector<std::string>{"walls"});
}

TEST_CASE("a kit piece has its generic slots in order, its collision and the size the plan gives it", "[core][native][kit]") {
    const ModularKit kit = kitOf(roomWithDoor());
    NativeScene scene = shellScene(roomWithDoor());
    requireOk(addKitToScene(scene, kit, {}).status);
    for (const KitPiece& piece : kit.pieces) {
        const NativeMesh* mesh = nullptr;
        for (const NativeMesh& m : scene.meshes) {
            if (m.name == piece.mesh) mesh = &m;
        }
        REQUIRE(mesh != nullptr);
        INFO(piece.id);
        int last = -1;
        for (const NativeSubmesh& sub : mesh->submeshes) {
            const auto at = std::find(piece.slotNames.begin(), piece.slotNames.end(), sub.slot);
            REQUIRE(at != piece.slotNames.end());
            const int index = static_cast<int>(at - piece.slotNames.begin());
            CHECK(index > last);
            last = index;
        }
        CHECK(mesh->collision == (piece.collision.empty() ? AssemblyCollision::None : AssemblyCollision::Ucx));
        CHECK(mesh->hulls.size() == piece.collision.size());
        CHECK(mesh->boundsMax.z == Approx(piece.height).margin(1e-4));
        CHECK(static_cast<double>(mesh->boundsMax.x - mesh->boundsMin.x) == Approx(piece.length).margin(1e-3));
        CHECK(static_cast<double>(mesh->boundsMax.y - mesh->boundsMin.y) == Approx(piece.thickness).margin(1e-3));
        CHECK(mesh->uvs.size() == 1);
        CHECK(mesh->normals.size() == mesh->positions.size());
    }
}

TEST_CASE("the top and foot of a kit wall stay sharp, so no groove shows where the next floor sits on it", "[core][native][kit]") {
    const ModularKit kit = kitOf(roomWithDoor());
    const double width = 0.01;
    int rounded = 0;
    for (const KitPiece& piece : kit.pieces) {
        if (piece.kind == KitPieceKind::Floor || piece.kind == KitPieceKind::Ceiling) continue;
        INFO(piece.id);
        const NativeKitPieceMesh sharp = makeKitPieceMesh(piece, NativeKitOptions{0.0, 2});
        const NativeKitPieceMesh made = makeKitPieceMesh(piece, NativeKitOptions{width, 2});
        requireOk(made.status);
        for (const Float3& p : made.mesh.positions) {
            CHECK_FALSE((p.z > 1e-4 && p.z < width + 1e-4));
            CHECK_FALSE((p.z < piece.height - 1e-4 && p.z > piece.height - width - 1e-4));
        }
        if (made.mesh.indices.size() > sharp.mesh.indices.size()) ++rounded;
    }
    CHECK(rounded > 0);
}

TEST_CASE("a stair made from a library asset gets no kit piece and a missing one does", "[core][native][kit][stairs]") {
    Project p = roomWithDoor();
    Floor upper;
    upper.id = "f2";
    upper.name = "Floor 2";
    p.plan.floors.push_back(upper);
    Stair stair;
    stair.id = "s1";
    stair.type = "straight";
    stair.x = 1.0;
    stair.y = 0.3;
    stair.width = 0.9;
    StairAsset asset;
    asset.id = "oak_stair";
    asset.size = {0.9, 3.0, 3.2};
    asset.top = 3.2;
    stair.asset = asset;
    p.plan.floors[0].stairs.push_back(stair);
    const auto covered = [&](bool inLibrary) {
        const BuildAssetSource source = [&](std::string_view id) -> std::optional<BuildAssetState> {
            if (!inLibrary || id != "oak_stair") return std::nullopt;
            BuildAssetState state;
            state.blendFile = "D:/Library/assets/items/oak_stair/asset.blend";
            state.size = ItemSize{0.9, 3.0, 3.2};
            return state;
        };
        return modularKit(p, kitBuildPlan(p, source, sampleMaterialSource()), KitKinds{true, true}).coveredStairs;
    };
    CHECK(covered(true).empty());
    CHECK(covered(false) == std::vector<Id>{"s1"});
}

TEST_CASE("the opening piece is cut and its reveal takes the slot of the opening", "[core][native][kit]") {
    const ModularKit kit = kitOf(roomWithDoor());
    const KitPiece* opening = pieceOf(kit, KitPieceKind::Opening);
    REQUIRE(opening != nullptr);
    REQUIRE(opening->openings.size() == 1);
    const NativeKitPieceMesh made = makeKitPieceMesh(*opening, NativeKitOptions{0.0, 2});
    requireOk(made.status);
    CHECK(made.openingsNotCut.empty());
    const std::string reveal = opening->openings[0].materials.revealSlot;
    const auto sub = std::find_if(made.mesh.submeshes.begin(), made.mesh.submeshes.end(), [&](const NativeSubmesh& s) { return s.slot == reveal; });
    REQUIRE(sub != made.mesh.submeshes.end());
    CHECK(sub->indexCount > 0);
    // The door leaves a hole through the wall: the piece holds less than the same wall without it.
    const double wallVolume = opening->length * opening->thickness * opening->height;
    const double volume = meshVolume(made.mesh);
    CHECK(volume > 0.0);
    CHECK(volume < wallVolume - 0.5 * 0.9 * 2.1 * opening->thickness);
    CHECK(meshIsClosed(made.mesh));
}

TEST_CASE("the same piece is made again as the same mesh", "[core][native][kit]") {
    const ModularKit kit = kitOf(roomWithDoor());
    for (const KitPiece& piece : kit.pieces) {
        const NativeKitPieceMesh a = makeKitPieceMesh(piece, {});
        const NativeKitPieceMesh b = makeKitPieceMesh(piece, {});
        requireOk(a.status);
        CHECK(a.mesh.hash == b.mesh.hash);
    }
}

TEST_CASE("the kit takes the place of the walls it covers and keeps the rest of the shell", "[core][native][kit]") {
    const ModularKit kit = kitOf(roomWithDoor());
    NativeScene scene = shellScene(roomWithDoor());
    const NativeKitAdded added = addKitToScene(scene, kit, {});
    requireOk(added.status);
    CHECK(added.removedInstances == 1);
    std::set<std::string> kinds;
    for (const NativeInstance& instance : scene.instances) kinds.insert(instance.kind);
    CHECK(kinds == std::set<std::string>{"floor", "kit", "thresholds"});
    for (const NativeInstance& instance : scene.instances) CHECK(instance.mesh < scene.meshes.size());
    std::set<std::size_t> used;
    for (const NativeInstance& instance : scene.instances) used.insert(instance.mesh);
    CHECK(used.size() == scene.meshes.size());
}

TEST_CASE("floor and ceiling tiles replace the floor and ceiling of the shell", "[core][native][kit]") {
    const ModularKit kit = kitOf(roomWithDoor(), KitKinds{true, true});
    const KitPiece* tile = pieceOf(kit, KitPieceKind::Floor);
    REQUIRE(tile != nullptr);
    NativeScene scene = shellScene(roomWithDoor());
    const NativeKitAdded added = addKitToScene(scene, kit, {});
    requireOk(added.status);
    CHECK(std::find(added.covers.begin(), added.covers.end(), "floor") != added.covers.end());
    CHECK(added.removedInstances == 2);
    for (const NativeInstance& instance : scene.instances) CHECK(instance.kind != "floor");
}

TEST_CASE("a library wall stays in the shell", "[core][native][kit]") {
    const ModularKit kit = kitOf(roomWithDoor());
    NativeScene scene = shellScene(roomWithDoor());
    NativeInstance library = scene.instances[0];
    library.library = NativeLibrarySource{"stone_wall", "", "key"};
    scene.instances.push_back(library);
    const NativeKitAdded added = addKitToScene(scene, kit, {});
    requireOk(added.status);
    CHECK(added.removedInstances == 1);
    CHECK(std::count_if(scene.instances.begin(), scene.instances.end(), [](const NativeInstance& i) { return i.kind == "walls"; }) == 1);
}

TEST_CASE("a placement gives each submesh the material key of its slot or of its catalog material", "[core][native][kit]") {
    const ModularKit kit = kitOf(roomWithDoor());
    NativeScene scene = shellScene(roomWithDoor());
    NativeMaterial plaster;
    plaster.key = "plaster_key";
    plaster.slot = "Living_Wall";
    plaster.library = "white_paint";
    plaster.hash = std::string(40, 'p');
    scene.materials.push_back(plaster);
    ModularKit changed = kit;
    for (KitPlacement& placement : changed.placements) {
        placement.slotNames.assign(changed.pieces.front().slotNames.size(), "");
        placement.materials.assign(placement.slotNames.size(), "");
        if (placement.slotNames.size() > 1) placement.slotNames[1] = "Living_Wall";
    }
    requireOk(addKitToScene(scene, changed, {}).status);
    bool found = false;
    for (const NativeInstance& instance : scene.instances) {
        if (instance.kind != "kit") continue;
        const NativeMesh& mesh = scene.meshes[instance.mesh];
        REQUIRE(instance.materials.size() == mesh.submeshes.size());
        for (std::size_t i = 0; i < mesh.submeshes.size(); ++i) {
            if (mesh.submeshes[i].slot == "S1") {
                found = true;
                CHECK(instance.materials[i] == "plaster_key");
            }
        }
    }
    CHECK(found);
}

TEST_CASE("a native assembly lists the kit pieces in the shared kit folder with one component for each set of materials", "[core][native][kit]") {
    const ModularKit kit = kitOf(roomWithDoor());
    NativeScene scene = shellScene(roomWithDoor());
    requireOk(addKitToScene(scene, kit, {}).status);
    const ExportAssembly assembly = nativeSceneToAssembly(scene, [](const NativeMesh& m) { return "Meshes/" + m.hash + ".glb"; });
    std::map<std::string, const AssemblyMesh*> byId;
    for (const AssemblyMesh& mesh : assembly.meshes) byId[mesh.id] = &mesh;
    for (const KitPiece& piece : kit.pieces) {
        const auto it = byId.find("kit:" + piece.id);
        REQUIRE(it != byId.end());
        CHECK(it->second->role == AssemblyMeshRole::Kit);
        CHECK(it->second->asset == piece.mesh);
        CHECK(it->second->folder.rfind("Kit/", 0) == 0);
        const std::string kindWord = piece.id.substr(0, piece.id.find('_'));
        CHECK(it->second->folder == "Kit/" + kindWord);
        int instances = 0;
        for (const AssemblyComponent& c : assembly.components) {
            if (c.mesh != it->first) continue;
            CHECK(c.name.rfind("Kit_" + piece.id + "_", 0) == 0);
            instances += c.kind == AssemblyComponentKind::Instanced ? static_cast<int>(c.instances.size()) : 1;
        }
        CHECK(instances == piece.count);
    }
}

TEST_CASE("the placement turns and moves the piece as the layout says", "[core][native][kit]") {
    const ModularKit kit = kitOf(roomWithDoor());
    NativeScene scene = shellScene(roomWithDoor());
    requireOk(addKitToScene(scene, kit, {}).status);
    std::size_t k = 0;
    for (const NativeInstance& instance : scene.instances) {
        if (instance.kind != "kit") continue;
        const KitPlacement& placement = kit.placements[k++];
        CHECK(instance.transform[12] == Approx(placement.location.x).margin(1e-9));
        CHECK(instance.transform[13] == Approx(placement.location.y).margin(1e-9));
        CHECK(instance.transform[14] == Approx(placement.location.z).margin(1e-9));
        CHECK(instance.transform[0] == Approx(std::cos(placement.rotationZ)).margin(1e-9));
        CHECK(instance.floor == placement.floor);
    }
    CHECK(k == kit.placements.size());
}

TEST_CASE("the kit step writes the layout and counts what it made", "[core][native][kit]") {
    TempDir dir("nkit-step");
    const Project p = roomWithDoor();
    nativeexport::State state;
    state.link = true;
    state.staging = dir.path();
    state.kit = kitOf(p);
    state.projectName = "House";
    NativeBuildContext context;
    context.scene = shellScene(p);
    const NativeStep* kitStep = nullptr;
    for (const NativeStep* step : nativeSteps(NativePhase::Export)) {
        if (step->id() == "kit") kitStep = step;
    }
    REQUIRE(kitStep != nullptr);
    {
        const nativeexport::Scope scope(state);
        requireOk(kitStep->run(context));
    }
    CHECK(state.kitWritten);
    CHECK(state.kitFile == "House_Kit.fbx");
    CHECK(state.kitLayoutName == "House_Kit_layout.json");
    CHECK(state.kitPieces == static_cast<int>(state.kit->pieces.size()));
    CHECK(state.kitPlacements == static_cast<int>(state.kit->placements.size()));
    std::ifstream in(dir.path() / state.kitLayoutName, std::ios::binary);
    const nlohmann::json layout = nlohmann::json::parse(in);
    CHECK(layout == kitLayoutToJson(*state.kit, "House", "House_Kit.fbx"));
    CHECK(layout.at("pieces").size() == state.kit->pieces.size());
    CHECK(layout.at("placements").size() == state.kit->placements.size());
    for (std::size_t i = 0; i < state.kit->pieces.size(); ++i) {
        CHECK(layout.at("pieces")[i].at("mesh") == state.kit->pieces[i].mesh);
        CHECK(layout.at("pieces")[i].at("count") == state.kit->pieces[i].count);
    }
}

TEST_CASE("the kit step does nothing for a plain export or a send without a kit", "[core][native][kit]") {
    TempDir dir("nkit-none");
    const Project p = roomWithDoor();
    const NativeStep* kitStep = nullptr;
    for (const NativeStep* step : nativeSteps(NativePhase::Export)) {
        if (step->id() == "kit") kitStep = step;
    }
    REQUIRE(kitStep != nullptr);
    NativeBuildContext context;
    context.scene = shellScene(p);
    const std::size_t instances = context.scene.instances.size();
    nativeexport::State plain;
    plain.link = false;
    plain.staging = dir.path();
    plain.kit = kitOf(p);
    {
        const nativeexport::Scope scope(plain);
        requireOk(kitStep->run(context));
    }
    CHECK_FALSE(plain.kitWritten);
    nativeexport::State noKit;
    noKit.link = true;
    noKit.staging = dir.path();
    {
        const nativeexport::Scope scope(noKit);
        requireOk(kitStep->run(context));
    }
    CHECK_FALSE(noKit.kitWritten);
    CHECK(context.scene.instances.size() == instances);
}

TEST_CASE("a kit is left out with the reason when there is no library", "[core][native][kit]") {
    const NativeKitPlan planned = planNativeKit(roomWithDoor(), std::nullopt);
    CHECK_FALSE(planned.kit.has_value());
    CHECK(planned.skipped == "No library is set, so the kit was left out.");
}

TEST_CASE("the kit of the sample apartment is made natively with the pieces and counts the plan gives", "[core][native][kit][sample]") {
    const fs::path plans = fs::path(PLYNTH_SAMPLES_DIR) / "plans";
    const GrayImageLoad load = loadGrayImage(plans / "apartment-01.png");
    REQUIRE(load.status.ok());
    const DetectionResult found = runDetection("orthogonal", *load.image, 100.0, {});
    Project p = makeNewProject();
    ApplyDetectionCommand apply("f1", found);
    REQUIRE(apply.apply(p).ok());
    clearMaterialDefaults(p);
    const ModularKit kit = kitOf(p);
    REQUIRE_FALSE(kit.pieces.empty());

    NativeScene scene = shellScene(p);
    const NativeKitAdded added = addKitToScene(scene, kit, {});
    requireOk(added.status);
    CHECK(added.pieces == static_cast<int>(kit.pieces.size()));
    CHECK(added.placements == static_cast<int>(kit.placements.size()));
    CHECK(scene.meshes.size() == kit.pieces.size() + 2);

    std::map<std::string, int> placed;
    for (const NativeInstance& instance : scene.instances) {
        if (instance.kind == "kit") ++placed[instance.id];
    }
    std::set<std::string> names;
    for (const NativeMesh& mesh : scene.meshes) names.insert(mesh.name);
    for (const KitPiece& piece : kit.pieces) {
        CHECK(names.count(piece.mesh) == 1);
        CHECK(placed[piece.id] == piece.count);
    }
    int notClosed = 0;
    for (const NativeMesh& mesh : scene.meshes) {
        if (mesh.name.rfind("SM_Kit_", 0) == 0 && mesh.hulls.empty()) ++notClosed;
    }
    CHECK(notClosed == 0);
    const ExportAssembly assembly = nativeSceneToAssembly(scene, [](const NativeMesh& m) { return "Meshes/" + m.hash + ".glb"; });
    int kitMeshes = 0;
    for (const AssemblyMesh& mesh : assembly.meshes) kitMeshes += mesh.role == AssemblyMeshRole::Kit ? 1 : 0;
    CHECK(kitMeshes == static_cast<int>(kit.pieces.size()));
}

TEST_CASE("with merge_parts the placed wall and floor pieces join one mesh of the shell for each floor", "[core][native][kit]") {
    const ModularKit kit = kitOf(roomWithDoor(), KitKinds{true, true});
    NativeScene scene = shellScene(roomWithDoor());
    NativeMaterial exteriorPaint = scene.materials[0];
    NativeMaterial inside;
    inside.key = "Living_Wall";
    inside.slot = "Living_Wall";
    inside.tileSize = 2.0;
    inside.hash = std::string(40, 'l');
    scene.materials.push_back(inside);
    ModularKit named = kit;
    for (KitPlacement& placement : named.placements) {
        const KitPiece* piece = nullptr;
        for (const KitPiece& p : named.pieces) {
            if (p.id == placement.piece) piece = &p;
        }
        placement.slotNames.assign(piece->slotNames.size(), "Exterior_Wall");
        placement.materials.assign(piece->slotNames.size(), "");
        if (placement.slotNames.size() > 1) placement.slotNames[1] = "Living_Wall";
    }
    NativeKitOptions options;
    options.mergeParts = true;
    const NativeKitAdded added = addKitToScene(scene, named, options);
    requireOk(added.status);
    CHECK_FALSE(added.merged.empty());
    CHECK(added.placements == 0);
    std::map<std::string, int> byKind;
    for (const NativeInstance& instance : scene.instances) ++byKind[instance.kind];
    CHECK(byKind["kit"] == 0);
    CHECK(byKind["walls"] == 1);
    CHECK(byKind["floor"] >= 1);
    for (const NativeInstance& instance : scene.instances) {
        if (instance.kind != "walls") continue;
        const NativeMesh& mesh = scene.meshes[instance.mesh];
        CHECK(mesh.collision == AssemblyCollision::Ucx);
        CHECK(mesh.boundsMax.x - mesh.boundsMin.x > 3.9f);
        for (const NativeSubmesh& sub : mesh.submeshes) CHECK((sub.slot == "Exterior_Wall" || sub.slot == "Living_Wall"));
    }
    // Every piece mesh stays in the scene for the shared kit, placed or not.
    std::set<std::string> names;
    for (const NativeMesh& mesh : scene.meshes) names.insert(mesh.name);
    for (const KitPiece& piece : named.pieces) CHECK(names.count(piece.mesh) == 1);
    (void)exteriorPaint;
}

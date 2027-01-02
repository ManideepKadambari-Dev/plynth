#include "NativeTestScene.h"
#include "StepTestSupport.h"

#include "native/CheckShapes.h"
#include "native/steps/BuildingGlass.h"
#include "native/steps/ExportState.h"

#include <plynth/core/native/LinkBundle.h>
#include <plynth/core/native/NativeOpenings.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <set>
#include <string>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// Adds a rectangle in a slot, its corners anticlockwise seen from the side the normal points to.
void addQuad(NativeMesh& mesh, const std::string& slot, const std::array<Float3, 4>& corners, Float3 normal)
{
    if (mesh.uvs.empty()) mesh.uvs.emplace_back();
    const std::uint32_t base = static_cast<std::uint32_t>(mesh.positions.size());
    for (const Float3& p : corners) {
        mesh.positions.push_back(p);
        mesh.normals.push_back(normal);
        mesh.uvs[0].push_back(Float2{p.y * 10.0f, p.z * 10.0f});
    }
    mesh.submeshes.push_back(NativeSubmesh{static_cast<std::uint32_t>(mesh.indices.size()), 6, slot});
    for (const std::uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) mesh.indices.push_back(base + i);
}

// A rectangle that faces +x at x, from y0 to y1 and z0 to z1.
std::array<Float3, 4> facingX(float x, float y0, float y1, float z0, float z1)
{
    return {Float3{x, y0, z0}, Float3{x, y1, z0}, Float3{x, y1, z1}, Float3{x, y0, z1}};
}

NativeMaterial material(const std::string& slot, NativeAlpha alpha)
{
    NativeMaterial m = plainMaterial(slot, slot);
    m.alpha = alpha;
    return m;
}

std::size_t place(NativeScene& scene, NativeMesh mesh, const std::string& name, const std::string& kind, const std::string& id, const std::string& group)
{
    mesh.name = "SM_T_" + name;
    setMeshHash(mesh);
    NativeInstance inst;
    inst.mesh = addSceneMesh(scene, std::move(mesh));
    inst.object = name;
    inst.kind = kind;
    inst.id = id;
    inst.floor = "f1";
    inst.group = group;
    scene.instances.push_back(inst);
    return scene.instances.size() - 1;
}

// A building of two rooms side by side, 4 m deep: r1 from y 0 to 2, r2 from y 2 to 5. Its front stands at x = 4. A fixed
// pane from y 0.5 to 1.5 belongs to r1; a sash that swings on a hinge at (4, 3, 1) has a pane from y 3.1 to 3.9 in r2.
NativeScene twoWindows()
{
    NativeScene scene;
    scene.building = "T";
    scene.materials = {material("Floor", NativeAlpha::Opaque), material("Frame", NativeAlpha::Opaque), material("Glass", NativeAlpha::Blend)};
    NativeMesh low;
    addQuad(low, "Floor", {Float3{0, 0, 0}, Float3{4, 0, 0}, Float3{4, 2, 0}, Float3{0, 2, 0}}, Float3{0, 0, 1});
    place(scene, low, "r1_Floor", "floor", "r1", "shell");
    NativeMesh high;
    addQuad(high, "Floor", {Float3{0, 2, 0}, Float3{4, 2, 0}, Float3{4, 5, 0}, Float3{0, 5, 0}}, Float3{0, 0, 1});
    place(scene, high, "r2_Floor", "floor", "r2", "shell");
    NativeMesh pane;
    addQuad(pane, "Glass", facingX(4.0f, 0.5f, 1.5f, 1.0f, 2.0f), Float3{1, 0, 0});
    pane.translucent = true;
    place(scene, pane, "o1_Window", "window", "o1", "openings");
    NativeMesh sash;
    addQuad(sash, "Frame", facingX(0.0f, 0.0f, 0.1f, 0.0f, 1.0f), Float3{1, 0, 0});
    addQuad(sash, "Glass", facingX(0.0f, 0.1f, 0.9f, 0.0f, 1.0f), Float3{1, 0, 0});
    sash.translucent = true;
    sash.collision = AssemblyCollision::Box;
    const std::size_t leaf = place(scene, sash, "o2_Sash", "window", "o2", "openings");
    scene.instances[leaf].transform[12] = 4.0;
    scene.instances[leaf].transform[13] = 3.0;
    scene.instances[leaf].transform[14] = 1.0;
    scene.instances[leaf].opening = NativeOpening{"o2", Vec3{4.0, 3.0, 1.0}, 45.0, false};
    return scene;
}

const NativeMesh* meshNamed(const NativeScene& scene, const std::string& name)
{
    for (const NativeMesh& m : scene.meshes) {
        if (m.name == name) return &m;
    }
    return nullptr;
}

const NativeInstance* instanceOf(const NativeScene& scene, const std::string& object)
{
    for (const NativeInstance& i : scene.instances) {
        if (i.object == object) return &i;
    }
    return nullptr;
}

}

TEST_CASE("the building's glass is one mesh whose panes know their room, their lit value and whether they swing", "[core][native][glass]") {
    NativeScene scene = twoWindows();
    const nativefar::RoomTable rooms = nativefar::roomTableOf(scene);
    REQUIRE(rooms.order == std::vector<std::string>{"r1", "r2"});
    const NativeOpeningsGlass leaves = nativeglass::joinBuildingGlass(scene, rooms);

    const NativeMesh* glass = meshNamed(scene, "SM_T_Glass");
    REQUIRE(glass != nullptr);
    CHECK(glass->translucent);
    CHECK(meshSlotNames(*glass) == std::vector<std::string>{"Glass"});
    REQUIRE(glass->positions.size() == 8);
    REQUIRE(glass->uvs.size() == 3);
    for (const auto& set : glass->uvs) REQUIRE(set.size() == 8);
    const double fixedValue = nativefar::windowValue({4.0, 1.0, 1.5}, {1, 0, 0});
    const double sashValue = nativefar::windowValue({4.0, 3.5, 1.5}, {1, 0, 0});
    int fixed = 0;
    int swinging = 0;
    for (std::size_t i = 0; i < 8; ++i) {
        CHECK(glass->positions[i].x == 4.0f);
        const bool sash = glass->positions[i].y > 2.0f;
        (sash ? swinging : fixed) += 1;
        CHECK(glass->uvs[1][i].x == (sash ? 1.0f : 0.0f));
        CHECK(std::abs(glass->uvs[1][i].y - (1.0 + (sash ? sashValue : fixedValue))) < 1e-5);
        CHECK(glass->uvs[2][i].x == (sash ? 2.0f : 1.0f));
    }
    CHECK(fixed == 4);
    CHECK(swinging == 4);
    // The sash's own pane is placed where the sash stands: its lower corner is 0.1 m past the hinge.
    CHECK(std::any_of(glass->positions.begin(), glass->positions.end(), [](const Float3& p) { return std::abs(p.y - 3.1f) < 1e-5f && p.z == 1.0f; }));

    const NativeInstance* placed = instanceOf(scene, "T_Glass");
    REQUIRE(placed != nullptr);
    CHECK(placed->group == "shell");
    CHECK(placed->kind == "glass");
    CHECK(placed->transform == kNativeIdentity);
    // The fixed pane's own mesh is gone, the sash keeps its glass and has a still copy without it.
    CHECK(instanceOf(scene, "o1_Window") == nullptr);
    CHECK(meshNamed(scene, "SM_T_o1_Window") == nullptr);
    const NativeInstance* sash = instanceOf(scene, "o2_Sash");
    REQUIRE(sash != nullptr);
    CHECK(scene.meshes[sash->mesh].submeshes.size() == 2);
    REQUIRE(leaves.stillOf.count(sash->mesh) == 1);
    const NativeMesh& still = scene.meshes[leaves.stillOf.at(sash->mesh)];
    CHECK(still.name == "SM_T_o2_Sash_Still");
    CHECK(meshSlotNames(still) == std::vector<std::string>{"Frame"});
    CHECK_FALSE(still.translucent);
    CHECK(still.positions.size() == 4);
    CHECK(still.collision == AssemblyCollision::Box);
    CHECK(leaves.glassOnly.empty());
    CHECK(leaves.rooms == std::vector<std::string>{"r1", "r2"});
    CHECK(scene.meshes.size() == 5);
}

TEST_CASE("a sash of glass alone has no still copy, and a building in two halves has two glass meshes", "[core][native][glass]") {
    NativeScene scene = twoWindows();
    NativeInstance& sash = scene.instances.back();
    NativeMesh pane;
    addQuad(pane, "Glass", facingX(0.0f, 0.0f, 1.0f, 0.0f, 1.0f), Float3{1, 0, 0});
    pane.name = "SM_T_o2_Pane";
    setMeshHash(pane);
    sash.mesh = addSceneMesh(scene, std::move(pane));
    sash.tags = {"Plynth.Window", "Plynth.Inside"};
    scene.instances[0].group = "shell_inside";
    const nativefar::RoomTable rooms = nativefar::roomTableOf(scene);
    const NativeOpeningsGlass leaves = nativeglass::joinBuildingGlass(scene, rooms);
    CHECK(leaves.stillOf.empty());
    const NativeInstance* leaf = instanceOf(scene, "o2_Sash");
    REQUIRE(leaf != nullptr);
    CHECK(leaves.glassOnly == std::set<std::size_t>{leaf->mesh});
    const NativeInstance* outside = instanceOf(scene, "T_Glass");
    const NativeInstance* inside = instanceOf(scene, "T_Glass_Inside");
    REQUIRE(outside != nullptr);
    REQUIRE(inside != nullptr);
    CHECK(outside->group == "shell_outside");
    CHECK(inside->group == "shell_inside");
    CHECK(scene.meshes[outside->mesh].name == "SM_T_Glass");
    CHECK(scene.meshes[inside->mesh].name == "SM_T_Glass_Inside");
    CHECK(scene.meshes[inside->mesh].uvs[1][0].x == 1.0f);
}

TEST_CASE("a fixed pane with its front alone gets a closed collision box", "[core][native][glass]") {
    NativeScene scene = twoWindows();
    scene.meshes[scene.instances[2].mesh].collision = AssemblyCollision::Box;
    nativeglass::joinBuildingGlass(scene, nativefar::roomTableOf(scene));
    const NativeMesh* glass = meshNamed(scene, "SM_T_Glass");
    REQUIRE(glass != nullptr);
    REQUIRE(glass->hulls.size() == 1);
    CHECK_FALSE(hullIsFlat(glass->hulls[0]));
    for (const Float3& p : glass->hulls[0]) CHECK(std::abs(p.x - 4.0f) < 0.006f);
}

TEST_CASE("decals and library assets keep their own see-through meshes", "[core][native][glass]") {
    NativeScene scene = twoWindows();
    scene.instances.pop_back();
    scene.instances.back().kind = "decal";
    const std::size_t meshes = scene.meshes.size();
    CHECK(nativeglass::joinBuildingGlass(scene, nativefar::roomTableOf(scene)).stillOf.empty());
    CHECK(instanceOf(scene, "T_Glass") == nullptr);
    CHECK(scene.meshes.size() == meshes);
    scene.instances.back().kind = "window";
    scene.instances.back().library = NativeLibrarySource{"window_oak", "", "0123456789abcdef"};
    nativeglass::joinBuildingGlass(scene, nativefar::roomTableOf(scene));
    CHECK(instanceOf(scene, "T_Glass") == nullptr);
}

TEST_CASE("the openings file names the still copies and the rooms", "[core][native][glass][openings]") {
    TempDir dir("glass-openings");
    NativeScene scene = twoWindows();
    const NativeOpeningsGlass leaves = nativeglass::joinBuildingGlass(scene, nativefar::roomTableOf(scene));
    const LinkBundleMade made = makeLinkBundle(scene, dir.path(), nullptr, {}, LinkBundleSettings{});
    requireOk(made.status);
    const NativeOpeningsOutcome written = writeNativeOpenings(scene, made.bundle, dir.path(), "T", leaves);
    requireOk(written.status);
    std::ifstream in(dir.path() / written.fileName, std::ios::binary);
    const nlohmann::json json = nlohmann::json::parse(in);
    CHECK(json.at("rooms") == nlohmann::json::array({"r1", "r2"}));
    CHECK_FALSE(json.contains("file"));
    REQUIRE(json.at("pieces").size() == 1);
    const nlohmann::json& piece = json.at("pieces")[0];
    CHECK(piece.at("still").at("mesh") == "SM_T_o2_Sash_Still");
    CHECK(piece.at("still").at("slots") == nlohmann::json::array({"Frame"}));
    CHECK(piece.at("still").at("collision") == "box");
    CHECK_FALSE(piece.contains("glass_only"));
    // The glass mesh of the bundle has the two extra UV sets the plugin reads.
    const auto glass = std::find_if(made.bundle.meshes.begin(), made.bundle.meshes.end(), [](const LinkBundleMesh& m) { return m.asset == "SM_T_Glass"; });
    REQUIRE(glass != made.bundle.meshes.end());
    for (const char* name : {"uv0", "uv1", "uv2"}) {
        CHECK(std::any_of(glass->streams.begin(), glass->streams.end(), [&](const GlbStream& s) { return s.name == name && s.type == "f32x2"; }));
    }
}

TEST_CASE("with baked wear on, every mesh of a link has a wear layer but the far version", "[core][native][wear]") {
    NativeBuildContext context;
    context.scene = twoWindows();
    context.scene.instances[1].group = "far";
    context.scene.meshes[0].colours.assign(4, Float4{0.25f, 1.0f, 0.5f, 1.0f});
    const std::string baked = context.scene.meshes[0].hash;
    const std::string bare = context.scene.meshes[2].hash;
    nativeexport::State state;
    state.link = true;
    const nativeexport::Scope scope(state);
    requireOk(runStep("wear_neutral", context, NativePhase::Export));
    CHECK(context.scene.meshes[2].colours.empty());
    state.bakeWear = true;
    requireOk(runStep("wear_neutral", context, NativePhase::Export));
    CHECK(context.scene.meshes[0].colours[0] == Float4{0.25f, 1.0f, 0.5f, 1.0f});
    CHECK(context.scene.meshes[0].hash == baked);
    CHECK(context.scene.meshes[1].colours.empty());
    REQUIRE(context.scene.meshes[2].colours.size() == 4);
    CHECK(context.scene.meshes[2].colours[3] == Float4{1.0f, 0.5f, 1.0f, 1.0f});
    CHECK(context.scene.meshes[2].hash != bare);
}

TEST_CASE("a changed pane goes into the glass of the whole building and every other pane stays", "[core][native][glass]") {
    TempDir dir("glass-swap");
    const fs::path file = dir.path() / "frame.bin";
    nativeexport::GlassFrame frame;
    NativeScene whole = twoWindows();
    nativeglass::joinBuildingGlass(whole, nativefar::roomTableOf(whole), nullptr, &frame);
    CHECK(frame.rooms == std::vector<std::string>{"r1", "r2"});
    const NativeMesh sent = *meshNamed(whole, "SM_T_Glass");

    nativeglass::keepGlassFrame(file, whole, frame);
    const auto kept = nativeglass::keptGlassFrame(file, sent.hash);
    REQUIRE(kept);
    CHECK(kept->middle == frame.middle);
    CHECK(kept->rooms == frame.rooms);
    CHECK_FALSE(nativeglass::keptGlassFrame(file, "other"));

    // A part of the building without the sash, before and after the fixed pane got wider.
    NativeScene part = twoWindows();
    part.instances.pop_back();
    NativeScene wider = part;
    NativeMesh& pane = wider.meshes[wider.instances[2].mesh];
    for (Float3& p : pane.positions) {
        if (p.y > 1.0f) p.y = 1.7f;
    }
    setMeshHash(pane);
    nativeglass::joinBuildingGlass(part, nativefar::roomTableOf(part), &*kept);
    nativeglass::joinBuildingGlass(wider, nativefar::roomTableOf(wider), &*kept);
    const NativeMesh* before = meshNamed(part, "SM_T_Glass");
    const NativeMesh* after = meshNamed(wider, "SM_T_Glass");
    REQUIRE(before != nullptr);
    REQUIRE(after != nullptr);

    CHECK_FALSE(nativeglass::swapGlass(sent, before, before).changed);
    const nativeglass::GlassSwap swap = nativeglass::swapGlass(sent, before, after);
    REQUIRE(swap.changed);
    REQUIRE(swap.mesh);
    // The glass of these windows has no collision, so the changed slots can show on their own.
    if (sent.hulls.empty()) {
        REQUIRE(swap.part);
        REQUIRE_FALSE(swap.slots.empty());
        std::size_t triangles = 0;
        for (const NativeSubmesh& sub : swap.mesh->submeshes) {
            if (std::find(swap.slots.begin(), swap.slots.end(), sub.slot) != swap.slots.end()) triangles += sub.indexCount / 3;
        }
        CHECK(meshTriangles(*swap.part) == triangles);
        CHECK(swap.part->submeshes.size() <= swap.slots.size());
    }
    CHECK(meshTriangles(*swap.mesh) == meshTriangles(sent));
    CHECK(swap.mesh->positions.size() == sent.positions.size());
    CHECK(swap.mesh->hash != sent.hash);
    const auto has = [&](float y) {
        return std::any_of(swap.mesh->positions.begin(), swap.mesh->positions.end(), [&](const Float3& p) { return p.y == y; });
    };
    CHECK(has(1.7f));
    CHECK_FALSE(has(1.5f));
    CHECK(std::count_if(swap.mesh->uvs[1].begin(), swap.mesh->uvs[1].end(), [](const Float2& m) { return m.x == 1.0f; }) == 4);

    // Putting it back gives the sent panes again, and a pane that was never sent does not fit.
    const nativeglass::GlassSwap back = nativeglass::swapGlass(*swap.mesh, after, before);
    REQUIRE(back.mesh);
    CHECK_FALSE(nativeglass::swapGlass(sent, &*back.mesh, &*back.mesh).changed);
    CHECK_FALSE(nativeglass::swapGlass(sent, after, before).mesh);
}

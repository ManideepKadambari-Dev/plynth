#include <catch2/catch_test_macros.hpp>

#include "NativeTestScenes.h"

#include "native/ViewWeathering.h"

#include <plynth/core/native/ViewScene.h>

#include <catch2/catch_approx.hpp>

#include <memory>

using namespace plynth;
using namespace plynth::testscenes;

namespace {

ViewScene viewOf(const NativeScene& scene, long long budget = 1LL << 40) {
    ViewSceneOptions options;
    options.memoryBudget = budget;
    options.threads = 2;
    return makeViewScene(std::make_shared<const NativeScene>(scene), options);
}

}

TEST_CASE("a two floor scene is grouped into shell, site, far and one interior per floor", "[native][view]") {
    const ViewScene view = viewOf(twoFloorScene());
    REQUIRE(view.groups.size() == 5);
    CHECK(view.groups[0].kind == ViewGroupKind::Shell);
    CHECK(view.groups[1].kind == ViewGroupKind::Site);
    CHECK(view.groups[2].kind == ViewGroupKind::Far);
    CHECK(view.groups[3].kind == ViewGroupKind::Interior);
    CHECK(view.groups[3].floor == "f1");
    CHECK(view.groups[4].kind == ViewGroupKind::Interior);
    CHECK(view.groups[4].floor == "f2");
}

TEST_CASE("instances of one mesh share one batch and one mesh", "[native][view]") {
    const ViewScene view = viewOf(twoFloorScene());
    const ViewGroup& shell = view.groups[0];
    std::size_t wallBatch = 0;
    for (const auto& batch : shell.batches)
        if (batch.mesh == 0)
            wallBatch = batch.transforms.size();
    CHECK(wallBatch == 3);
    CHECK(view.meshes.size() == 5);
    CHECK(view.groups[3].batches.size() == 1);
    CHECK(view.groups[4].batches.size() == 1);
    CHECK(view.groups[3].batches[0].mesh == view.groups[4].batches[0].mesh);
    CHECK(view.groups[3].batches[0].materials.size() == 1);
    CHECK(view.groups[0].triangles == 3 * 12 + 12);
}

TEST_CASE("view LODs never change the scene", "[native][view][lod]") {
    NativeScene scene = twoFloorScene();
    scene.meshes.push_back(gridMesh("SM_Big", 20, 20, "big"));
    scene.instances.push_back(placed(5, "item", "f1", 0, 0, 0));
    const NativeScene before = scene;
    const ViewScene view = viewOf(scene);
    REQUIRE(*view.scene == before);
    const ViewMesh& big = view.meshes[5];
    REQUIRE(big.lods.size() >= 2);
    CHECK(big.lods[0].indices.empty());
    CHECK(big.lods[1].indices.size() < scene.meshes[5].indices.size());
    CHECK(big.lods[1].submeshes.size() == 1);
    CHECK(big.lods[1].submeshes[0].indexCount == big.lods[1].indices.size());
    CHECK(view.meshes[0].lods.size() == 1);
}

TEST_CASE("view LODs can be switched off", "[native][view][lod]") {
    NativeScene scene = twoFloorScene();
    scene.meshes.push_back(gridMesh("SM_Big", 20, 20, "big"));
    scene.instances.push_back(placed(5, "item", "f1", 0, 0, 0));
    ViewSceneOptions options;
    options.viewLods = false;
    options.memoryBudget = 1LL << 40;
    const ViewScene view = makeViewScene(std::make_shared<const NativeScene>(scene), options);
    CHECK(view.meshes[5].lods.size() == 1);
}

TEST_CASE("the lod for a distance follows fromDistance", "[native][view][lod]") {
    ViewMesh mesh;
    mesh.lods.resize(3);
    mesh.lods[1].fromDistance = 30.0;
    mesh.lods[2].fromDistance = 80.0;
    CHECK(viewLodFor(mesh, 5.0) == 0);
    CHECK(viewLodFor(mesh, 30.0) == 1);
    CHECK(viewLodFor(mesh, 79.0) == 1);
    CHECK(viewLodFor(mesh, 500.0) == 2);
}

TEST_CASE("the budget warning appears only over the budget", "[native][view][budget]") {
    const NativeScene scene = twoFloorScene();
    CHECK(viewOf(scene, 1LL << 40).warning.empty());
    const ViewScene tight = viewOf(scene, 1);
    CHECK_FALSE(tight.warning.empty());
    CHECK(tight.budget == 1);
    CHECK(tight.bytes > 1);
}

TEST_CASE("outside the building only shell, site and far are drawn", "[native][view][groups]") {
    const ViewScene view = viewOf(twoFloorScene());
    ViewCamera far;
    far.position = {500, 500, 20};
    const auto shown = visibleViewGroups(view, far);
    CHECK(shown == std::vector<std::size_t>{0, 1, 2});

    ViewCamera near;
    near.position = {-3, -3, 1};
    const auto close = visibleViewGroups(view, near);
    CHECK(std::find(close.begin(), close.end(), 2) == close.end());
}

TEST_CASE("a tight budget keeps interiors unloaded except the floor the camera needs", "[native][view][groups]") {
    const ViewScene view = viewOf(twoFloorScene(), 1);
    ViewCamera inside;
    inside.position = {5, 5, 1.5};
    auto shown = visibleViewGroups(view, inside);
    CHECK(std::find(shown.begin(), shown.end(), 3) != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), 4) == shown.end());

    ViewCamera cut;
    cut.position = {500, 500, 1};
    cut.cutFloor = "f2";
    shown = visibleViewGroups(view, cut);
    CHECK(std::find(shown.begin(), shown.end(), 4) != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), 3) == shown.end());
}

TEST_CASE("close to the building from outside the rooms load while the budget allows", "[native][view][groups]") {
    ViewCamera near;
    near.position = {-3, -3, 1};
    const ViewScene roomy = viewOf(twoFloorScene());
    const auto shown = visibleViewGroups(roomy, near);
    CHECK(std::find(shown.begin(), shown.end(), 3) != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), 4) != shown.end());

    const ViewScene tight = viewOf(twoFloorScene(), 1);
    const auto few = visibleViewGroups(tight, near);
    CHECK(std::find(few.begin(), few.end(), 4) == few.end());

    ViewCamera far;
    far.position = {500, 500, 20};
    const auto distant = visibleViewGroups(roomy, far);
    CHECK(std::find(distant.begin(), distant.end(), 3) == distant.end());
}

TEST_CASE("every map role of a material reaches the view's texture list", "[native][view][textures]") {
    NativeScene scene = twoFloorScene();
    scene.materials[0].textures.clear();
    for (const char* role : {"base_color", "normal", "metallic_roughness", "roughness", "metallic", "occlusion", "emission"}) {
        LibraryTexture texture;
        texture.hash = std::string("h_") + role;
        texture.file = std::string("does/not/exist/") + role + ".png";
        texture.role = role;
        texture.width = 64;
        texture.height = 64;
        scene.materials[0].textures.push_back(texture);
    }
    ViewSceneOptions options;
    options.memoryBudget = 1LL << 40;
    options.threads = 1;
    const ViewScene view = makeViewScene(std::make_shared<const NativeScene>(scene), options);
    CHECK(view.textures.size() == 7);
}

TEST_CASE("a roomy budget loads the other interiors too", "[native][view][groups]") {
    const ViewScene view = viewOf(twoFloorScene());
    ViewCamera inside;
    inside.position = {5, 5, 1.5};
    const auto shown = visibleViewGroups(view, inside);
    CHECK(std::find(shown.begin(), shown.end(), 4) != shown.end());
}

TEST_CASE("small textures are shown as they are and missing ones fall back", "[native][view][textures]") {
    NativeScene scene = twoFloorScene();
    LibraryTexture small;
    small.hash = "aaaa";
    small.file = "does/not/exist/small.png";
    small.role = "base_color";
    small.width = 16;
    small.height = 16;
    LibraryTexture big = small;
    big.hash = "bbbb";
    big.file = "does/not/exist/big.png";
    big.width = 4096;
    big.height = 2048;
    scene.materials[0].textures = {small, big};
    ViewSceneOptions options;
    options.memoryBudget = 1LL << 40;
    options.textureSize = 1024;
    options.textureCache = std::filesystem::temp_directory_path() / "plynth_view_tex_test";
    options.threads = 1;
    const ViewScene view = makeViewScene(std::make_shared<const NativeScene>(scene), options);
    REQUIRE(view.textures.size() == 2);
    CHECK(view.textures[0].display == view.textures[0].full);
    CHECK(view.textures[0].displaySize == 16);
    CHECK(view.textures[1].display == view.textures[1].full);
    CHECK(view.textures[1].displaySize == 4096);
    CHECK(view.textures[0].fullSize == 16);
    CHECK(view.textures[1].fullSize == 4096);
}

TEST_CASE("a missing glb gives a status", "[native][view]") {
    const auto load = loadViewScene("does/not/exist/building.glb", {});
    CHECK_FALSE(load.status.ok());
}

TEST_CASE("batches carry their kind and floor so a floor cut is exact", "[native][view][groups]") {
    const ViewScene view = viewOf(twoFloorScene());
    bool wallsOnF1 = false;
    for (const auto& batch : view.groups[0].batches)
        if (batch.kind == "walls" && batch.floor == "f1")
            wallsOnF1 = true;
    CHECK(wallsOnF1);
    CHECK(view.groups[4].batches[0].floor == "f2");
    CHECK(view.groups[4].batches[0].kind == "item");
}

TEST_CASE("painted weathering becomes a factor on the base colour of a mesh's material", "[native][view][weathering]") {
    using Catch::Approx;
    // Full dirt takes 85% of the way to the dirt colour, full streaks darken by 70% of the streak colour.
    const auto dirty = nativeview::weatheredColour({0.5f, 0.5f, 0.5f}, Float4{1.0f, 0.0f, 0.0f, 1.0f});
    CHECK(dirty[0] == Approx(0.5 + (0.16 - 0.5) * 0.85));
    CHECK(dirty[2] == Approx(0.5 + (0.08 - 0.5) * 0.85));
    const auto streaked = nativeview::weatheredColour({0.5f, 0.5f, 0.5f}, Float4{0.0f, 1.0f, 0.0f, 1.0f});
    CHECK(streaked[0] == Approx(0.5 * (1.0 - 0.65 * 0.7)));
    const auto worn = nativeview::weatheredColour({0.5f, 0.5f, 0.5f}, Float4{0.0f, 0.0f, 1.0f, 1.0f});
    CHECK(worn[0] == Approx(0.5 + (0.78 - 0.5) * 0.6));

    NativeScene scene = twoFloorScene();
    NativeMaterial wall;
    wall.key = "wall";
    wall.slot = "wall";
    wall.baseColour = {0.5f, 0.5f, 0.5f, 1.0f};
    std::erase_if(scene.materials, [](const NativeMaterial& m) { return m.slot == "wall" || m.key == "wall"; });
    scene.materials.push_back(wall);
    NativeMesh& mesh = scene.meshes[0];
    mesh.weathering.assign(mesh.positions.size(), Float4{0.0f, 0.0f, 0.0f, 1.0f});
    mesh.weathering[0] = {1.0f, 0.0f, 0.0f, 1.0f};
    const ViewScene view = viewOf(scene);
    REQUIRE(view.meshes[0].shade.size() == mesh.positions.size());
    CHECK(view.meshes[0].shade[0].x == Approx(dirty[0] / 0.5));
    CHECK(view.meshes[0].shade[1].x == Approx(1.0));
    CHECK(view.meshes[1].shade.empty());
}

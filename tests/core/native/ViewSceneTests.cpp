#include <catch2/catch_test_macros.hpp>

#include "NativeTestScenes.h"

#include "native/ViewWeathering.h"

#include <plynth/core/native/ViewScene.h>

#include <catch2/catch_approx.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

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

TEST_CASE("the budgets come from the graphics card and leave room for full size maps", "[native][view][budget]") {
    constexpr long long kGigabyte = 1024LL * 1024 * 1024;
    const auto scene = std::make_shared<const NativeScene>(twoFloorScene());
    ViewSceneOptions options;
    options.threads = 1;
    options.graphicsMemory = 6 * kGigabyte;
    const ViewScene six = makeViewScene(scene, options);
    CHECK(six.budget == 3 * kGigabyte);
    CHECK(six.groupBudget == 2 * kGigabyte);
    // However large the card is, the groups stop at 2.5 GB and the rest is for full size maps.
    options.graphicsMemory = 24 * kGigabyte;
    const ViewScene large = makeViewScene(scene, options);
    CHECK(large.budget == 12 * kGigabyte);
    CHECK(large.groupBudget == 5 * kGigabyte / 2);
    CHECK(large.ramBudget <= 4 * kGigabyte);
    CHECK(large.warning.empty());
}

TEST_CASE("the copies kept in RAM are counted beside the graphics memory", "[native][view][budget]") {
    const ViewScene view = viewOf(twoFloorScene());
    // A box has 24 vertices of 32 bytes and 36 indices of 4 bytes, so 912; a placement takes 80 bytes.
    CHECK(view.meshes[1].bytes == 24 * 32 + 36 * 4);
    CHECK(view.groups[3].bytes == 912 + 80);
    CHECK(view.groups[3].ramBytes == 912 + 80);
    CHECK(view.ramBase > 0);
    CHECK(view.ramBytes > view.ramBase);
    // Both floors place the same box, which is on the card once.
    CHECK(viewGroupBytes(view, {3, 4}) == 912 + 2 * 80);

    ViewSceneOptions options;
    options.memoryBudget = 1LL << 40;
    options.ramBudget = 1;
    const ViewScene tight = makeViewScene(std::make_shared<const NativeScene>(twoFloorScene()), options);
    CHECK(tight.warning.find("the PC's memory") != std::string::npos);
    // Beside the building and well above it: a camera on a floor's level inside the walls always gets that floor.
    ViewCamera close;
    close.position = {-3, -3, 8};
    const auto shown = visibleViewGroups(tight, close);
    CHECK(std::find(shown.begin(), shown.end(), 3) == shown.end());
    CHECK(std::find(shown.begin(), shown.end(), 4) == shown.end());
}

TEST_CASE("full size maps are given to the nearest materials while they fit", "[native][view][textures]") {
    ViewScene view = viewOf(twoFloorScene());
    ViewTexture map;
    map.full = "full.png";
    map.display = "display.png";
    map.displaySize = 1024;
    map.fullSize = 4096;
    map.displayBytes = 10;
    map.fullBytes = 100;
    view.textures = {map, map, map};
    view.materialTextures = {{0}, {1}, {2}};
    view.budget = 300;
    view.groupBudget = 200;
    const std::vector<ViewNearMaterial> nearby = {{0, 3.0}, {1, 1.0}, {2, 2.0}};
    // 200 bytes are left and each full map takes 90 more, so the farthest of the three stays small.
    CHECK(fullViewTextures(view, nearby, 100) == std::vector<std::size_t>{1, 2});
    CHECK(fullViewTextures(view, nearby, 0) == std::vector<std::size_t>{1, 2, 0});
    // Groups over the budget still leave the kept 100 bytes, so the nearest material is sharp.
    CHECK(fullViewTextures(view, nearby, 1000) == std::vector<std::size_t>{1});
    // A map that is full already gives way only to a clearly nearer one.
    CHECK(fullViewTextures(view, {{0, 1.2}, {1, 1.0}}, 1000, {0}) == std::vector<std::size_t>{0});
    CHECK(fullViewTextures(view, {{0, 3.0}, {1, 1.0}}, 1000, {0}) == std::vector<std::size_t>{1});
    view.textures[1].fullSize = 8192;
    CHECK(fullViewTextures(view, {{1, 1.0}}, 0).empty());
}

TEST_CASE("a picture counts four bytes a pixel and a third more for its smaller levels", "[native][view][textures]") {
    NativeScene scene = twoFloorScene();
    LibraryTexture big;
    big.hash = "cccc";
    big.file = "does/not/exist/big.png";
    big.role = "base_color";
    big.width = 4096;
    big.height = 4096;
    scene.materials[0].textures = {big, big};
    const ViewScene view = viewOf(scene);
    REQUIRE(view.textures.size() == 1);
    CHECK(view.materialTextures[0] == std::vector<std::size_t>{0});
    CHECK(view.textures[0].fullBytes == 89478485);
    // There is no scaled copy, so the file itself is on the card.
    CHECK(view.textures[0].displayBytes == 89478485);
    CHECK(view.groups[3].bytes == 912 + 80 + 89478485);
}

TEST_CASE("the distance to a material is to its own faces, not to the whole mesh", "[native][view]") {
    NativeScene scene = twoFloorScene();
    // 20 by 20 m in one metre squares: the front ten rows have one slot, the back ten another.
    NativeMesh floor = gridMesh("SM_Floor", 20, 20, "floor");
    floor.submeshes = {{0, 1200, "wall"}, {1200, 1200, "other"}};
    scene.meshes.push_back(floor);
    scene.instances.push_back(placed(5, "floor", "f1", 0, 0, 0));
    const ViewScene view = viewOf(scene);
    const ViewBatch* found = nullptr;
    for (const auto& batch : view.groups[0].batches)
        if (batch.mesh == 5)
            found = &batch;
    REQUIRE(found != nullptr);
    const auto front = viewBatchDistances(view, *found, {10, 2, 1}, 6.0);
    REQUIRE(front.size() == 2);
    CHECK(std::abs(front[0] - 1.0) < 1e-6);
    CHECK(std::isinf(front[1]));

    // The same place on the floor at twice the size: still one metre away in the world.
    ViewBatch doubled = *found;
    for (const std::size_t i : {0, 5, 10})
        doubled.transforms[0][i] = 2.0f;
    CHECK(std::abs(viewBatchDistances(view, doubled, {20, 4, 1}, 6.0)[0] - 1.0) < 1e-6);

    const std::vector<char> none(scene.instances.size(), 0);
    CHECK(std::isinf(viewBatchDistances(view, *found, {10, 2, 1}, 6.0, &none)[0]));
}

TEST_CASE("objects are found by name so one item can be shown alone", "[native][view][isolate]") {
    NativeScene scene = twoFloorScene();
    scene.instances[0].object = "f1_Walls";
    scene.instances[4].object = "sofa_i1_Leg"; // one part of the sofa
    scene.instances[4].id = "i1";
    scene.instances[5].object = "sofa_i10";
    scene.instances[5].id = "i10";
    const ViewScene view = viewOf(scene, 1);
    const ViewShowOnly only = viewObjectsNamed(view, {"sofa_i1", "f1_Walls", "f1_Thresholds"});
    CHECK(only.matched == 2);
    REQUIRE(only.instances.size() == scene.instances.size());
    CHECK(only.instances[0] == 1);
    CHECK(only.instances[1] == 0);
    CHECK(only.instances[4] == 1);
    CHECK(only.instances[5] == 0);
    CHECK(only.groups == std::vector<std::size_t>{0, 3});
    CHECK(viewObjectsNamed(view, {"chair_i7"}).matched == 0);
    CHECK(viewObjectsNamed(view, {}).matched == 0);

    // The room that holds the item is loaded from anywhere, even with no memory to spare.
    ViewCamera camera;
    camera.position = {500, 500, 20};
    camera.needed = only.groups;
    const auto shown = visibleViewGroups(view, camera);
    CHECK(std::find(shown.begin(), shown.end(), 3) != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), 4) == shown.end());
}

TEST_CASE("every placement of a batch keeps its place in the scene", "[native][view]") {
    const NativeScene scene = twoFloorScene();
    const ViewScene view = viewOf(scene);
    std::size_t placements = 0;
    for (const auto& group : view.groups)
        for (const auto& batch : group.batches) {
            REQUIRE(batch.instances.size() == batch.transforms.size());
            for (std::size_t i = 0; i < batch.instances.size(); ++i) {
                CHECK(scene.instances[batch.instances[i]].mesh == batch.mesh);
                CHECK(static_cast<float>(scene.instances[batch.instances[i]].transform[12]) == batch.transforms[i][12]);
                ++placements;
            }
        }
    CHECK(placements == scene.instances.size());
}

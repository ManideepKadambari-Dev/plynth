#include "NativeTestScene.h"
#include "StepTestSupport.h"
#include "../MaterialCatalogSupport.h"

#include "native/steps/AssetPlacement.h"
#include "native/steps/GlbPictures.h"
#include "native/steps/Pictures.h"

#include <plynth/core/BlenderDownload.h>
#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/OpeningAssets.h>
#include <plynth/core/native/LibraryGlb.h>
#include <plynth/core/native/SceneMaterials.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <fstream>
#include <map>
#include <set>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;
using Catch::Approx;

namespace {

// A library in a temporary folder whose assets are written as converted GLB files.
struct Library {
    explicit Library(const std::string& tag) : dir(tag), paths(libraryPaths(dir.path() / "lib"))
    {
        fs::create_directories(paths.assetStaging);
        fs::create_directories(paths.materialItems);
    }

    // An asset of boxes, one part each, with a slot and a material of the same name for every part.
    void add(const std::string& id, const std::vector<std::pair<std::string, NativeMesh>>& parts, const std::string& glassSlot = {})
    {
        NativeScene scene;
        scene.building = id;
        std::set<std::string> slots;
        for (const auto& [name, source] : parts) {
            NativeMesh mesh = source;
            mesh.name = name;
            mesh.uvs.assign(1, {});
            for (std::size_t i = 0; i < mesh.positions.size(); ++i) mesh.uvs[0].push_back(i % 3 == 0 ? Float2{0, 0} : (i % 3 == 1 ? Float2{1, 0} : Float2{0, 1}));
            mesh.collision = AssemblyCollision::Box;
            setMeshHash(mesh);
            for (const NativeSubmesh& sub : mesh.submeshes) {
                if (!slots.insert(sub.slot).second) continue;
                NativeMaterial m = plainMaterial(sub.slot, sub.slot);
                if (sub.slot == glassSlot) m.alpha = NativeAlpha::Blend;
                scene.materials.push_back(m);
            }
            NativeInstance inst;
            inst.mesh = addSceneMesh(scene, std::move(mesh));
            inst.object = name;
            inst.kind = "item";
            inst.group = "props";
            scene.instances.push_back(inst);
        }
        fs::create_directories(paths.assetItems / id);
        requireOk(writeGlb(scene, paths.assetItems / id / "asset.glb"));
        AssetGlbManifest manifest;
        manifest.converter = "testbox";
        requireOk(writeAssetGlbManifest(paths.assetItems / id, manifest));
    }

    TempDir dir;
    LibraryPaths paths;
};

// A build of the plan with the library, step by step.
struct Steps {
    Steps(const BuildPlan& plan, const Library& library)
    {
        input.plan = &plan;
        input.library = library.paths;
        context.input = &input;
    }

    NativeBuildInput input;
    NativeBuildContext context;
};

// The plan of one opening 1 m wide and 2.1 m high at x = 2 with a catalog asset 1 m wide and 2 m high in it.
BuildPlan planWithAsset(const std::string& asset, OpeningFit fit, OpeningType type = OpeningType::Door)
{
    BuildPlan plan = openingPlan();
    OpeningBuild& opening = plan.floors[0].openings[0];
    opening.type = type;
    opening.fit = fit;
    opening.plynthFrame = fit == OpeningFit::LeafOnly;
    const std::vector<OpeningAssetBuild> copies = openingAssetBuilds(opening, 0.0, asset, ItemSize{1.0, 0.1, 2.0}, true);
    FloorFinish finish;
    finish.floor = "f1";
    OpeningAssetPlacement placed;
    placed.opening = "o1";
    placed.build = copies.front();
    placed.repeats.assign(copies.begin() + 1, copies.end());
    finish.openingAssets.push_back(placed);
    plan.finish.push_back(finish);
    return plan;
}

NativeMesh doorBox() { return boxMesh({-0.5, -0.05, 0.0}, {0.5, 0.05, 2.0}, "Wood"); }

const NativeMaterial* materialNamed(const NativeScene& scene, const std::string& key)
{
    for (const NativeMaterial& m : scene.materials) {
        if (m.key == key) return &m;
    }
    return nullptr;
}

}

TEST_CASE("a catalog door is placed in its opening and Plynth's own door is not built", "[core][native][openings][assets]") {
    Library library("placed-door");
    library.add("oak_door", {{"panel", doorBox()}});
    const BuildPlan plan = planWithAsset("oak_door", OpeningFit::Stretch);
    Steps f(plan, library);
    requireOk(runStep("opening_assets", f.context));
    requireOk(runStep("fills", f.context));
    CHECK(f.context.objects.empty());
    CHECK(f.context.problems.empty());
    REQUIRE(f.context.scene.instances.size() == 1);
    const NativeInstance& door = f.context.scene.instances[0];
    CHECK(door.object == "oak_door_o1");
    CHECK(door.kind == "door");
    CHECK(door.id == "o1");
    CHECK(door.group == "openings");
    CHECK_FALSE(door.opening.has_value());
    REQUIRE(door.library.has_value());
    CHECK(door.library->asset == "oak_door");
    CHECK(door.transform[12] == Approx(2.0));
    CHECK(door.transform[13] == Approx(0.0).margin(1e-9));
    // 2.1 m over the asset's 2 m.
    CHECK(door.transform[10] == Approx(1.05));

    // It stands still, so it has no collision, whatever the asset brought, and the collision step gives it none.
    requireOk(runStep("collision", f.context));
    CHECK(f.context.scene.meshes[door.mesh].collision == AssemblyCollision::None);
}

TEST_CASE("a repeat fit places every copy side by side as one shared mesh", "[core][native][openings][assets]") {
    Library library("placed-repeat");
    library.add("slim_window", {{"pane", boxMesh({-0.2, -0.05, 0.0}, {0.2, 0.05, 2.0}, "Glass")}}, "Glass");
    BuildPlan plan = planWithAsset("slim_window", OpeningFit::Stretch, OpeningType::Window);
    OpeningBuild& opening = plan.floors[0].openings[0];
    opening.fit = OpeningFit::Repeat;
    // 1 m of opening over a copy 0.33 m wide gives three copies a third of a metre apart.
    const std::vector<OpeningAssetBuild> copies = openingAssetBuilds(opening, 0.0, "slim_window", ItemSize{0.33, 0.1, 2.0}, true);
    REQUIRE(copies.size() == 3);
    plan.finish[0].openingAssets[0].build = copies[0];
    plan.finish[0].openingAssets[0].repeats = {copies[1], copies[2]};
    Steps f(plan, library);
    requireOk(runStep("opening_assets", f.context));
    const NativeScene& scene = f.context.scene;
    REQUIRE(scene.instances.size() == 3);
    CHECK(scene.meshes.size() == 1);
    CHECK(scene.instances[0].object == "slim_window_o1");
    CHECK(scene.instances[2].object == "slim_window_o1_3");
    CHECK(scene.instances[0].kind == "window");
    CHECK(std::fabs(scene.instances[1].transform[12] - scene.instances[0].transform[12]) == Approx(1.0 / 3.0));
    CHECK(scene.instances[1].transform[12] == Approx(2.0));
}

TEST_CASE("an asset that cannot be read leaves a warning and the door Plynth builds", "[core][native][openings][assets]") {
    Library library("placed-broken");
    library.add("oak_door", {{"panel", doorBox()}});
    std::ofstream(library.paths.assetItems / "oak_door" / "asset.glb", std::ios::binary | std::ios::trunc) << "not a model";
    for (const std::string asset : {"oak_door", "never_there"}) {
        INFO(asset);
        const BuildPlan plan = planWithAsset(asset, OpeningFit::LeafOnly);
        Steps f(plan, library);
        requireOk(runStep("opening_assets", f.context));
        CHECK(f.context.scene.instances.empty());
        REQUIRE(f.context.problems.size() == 1);
        CHECK(f.context.problems[0].code == "fill_asset_failed");
        CHECK(f.context.problems[0].severity == BuildSeverity::Warning);
        CHECK(f.context.problems[0].object == "o1");
        requireOk(runStep("fills", f.context));
        // The whole door, not only the frame that would go round the asset.
        REQUIRE(f.context.objects.size() == 2);
        CHECK(f.context.objects[0].object == "f1_o1_Door");
        CHECK(f.context.objects[1].object == "f1_o1_Leaf");
    }
}

TEST_CASE("a leaf only asset swings on its hinge inside Plynth's frame", "[core][native][openings][assets]") {
    Library library("placed-leaf");
    library.add("plank_leaf", {{"leaf", doorBox()}, {"knob", boxMesh({0.35, -0.1, 0.9}, {0.4, 0.1, 1.0}, "Brass")}});
    for (const HingeEnd hinge : {HingeEnd::Start, HingeEnd::End}) {
        BuildPlan plan = planWithAsset("plank_leaf", OpeningFit::LeafOnly);
        OpeningBuild& opening = plan.floors[0].openings[0];
        opening.hinge = hinge;
        plan.finish[0].openingAssets[0].build = openingAssetBuilds(opening, 0.0, "plank_leaf", ItemSize{1.0, 0.1, 2.0}, true).front();
        Steps f(plan, library);
        requireOk(runStep("opening_assets", f.context));
        requireOk(runStep("fills", f.context));
        REQUIRE(f.context.objects.size() == 1);
        CHECK(f.context.objects[0].object == "f1_o1_Frame");
        CHECK_FALSE(f.context.objects[0].hinge.has_value());

        // Both parts of the asset turn as one mesh, whose origin is the hinge.
        REQUIRE(f.context.scene.instances.size() == 1);
        const NativeInstance& leaf = f.context.scene.instances[0];
        CHECK(leaf.object == "f1_o1_Leaf");
        CHECK_FALSE(leaf.library.has_value());
        REQUIRE(leaf.opening.has_value());
        CHECK(leaf.opening->door);
        const bool start = hinge == HingeEnd::Start;
        CHECK(leaf.opening->hinge.x == Approx(start ? 1.55 : 2.45));
        CHECK(leaf.opening->openAngle == Approx(start ? -90.0 : 90.0));
        CHECK(leaf.transform[12] == Approx(leaf.opening->hinge.x));
        const NativeMesh& mesh = f.context.scene.meshes[leaf.mesh];
        CHECK(mesh.boundsMin.x == Approx(start ? 0.0f : -0.9f).margin(1e-5));
        CHECK(mesh.boundsMax.x == Approx(start ? 0.9f : 0.0f).margin(1e-5));
        CHECK(mesh.boundsMax.z == Approx(2.05f));
        CHECK(mesh.submeshes.size() == 2);
        CHECK(mesh.submeshes[0].slot == "PlankLeaf_Wood");
        REQUIRE(leaf.materials.size() == 2);
        CHECK(leaf.materials[0] == "asset:plank_leaf:Wood");
        // The boxes keep facing outward, also in the mirrored leaf: 0.9 by 0.1 by 2.05 and 0.045 by 0.2 by 0.1025.
        CHECK(meshVolume(mesh) == Approx(0.9 * 0.1 * 2.05 + 0.045 * 0.2 * 0.1025).epsilon(1e-4));
        for (std::size_t t = 0; t < mesh.indices.size(); t += 3) {
            const Vec3 a = nativekit::toVec(mesh.positions[mesh.indices[t]]);
            const Vec3 b = nativekit::toVec(mesh.positions[mesh.indices[t + 1]]);
            const Vec3 c = nativekit::toVec(mesh.positions[mesh.indices[t + 2]]);
            CHECK(nativekit::dot(nativekit::triangleNormal(a, b, c), nativekit::toVec(mesh.normals[mesh.indices[t]])) > 0.99);
        }
    }
}

TEST_CASE("an asset converted by an older Plynth or from another source is converted again by a build", "[core][native][items][assets]") {
    // The library cannot really convert these: the source type has no converter. The warning shows that the build tried.
    for (const bool oldConverter : {true, false}) {
        Library library(oldConverter ? "placed-old-converter" : "placed-other-source");
        library.add("chair_a", {{"seat", boxMesh({-0.2, -0.2, 0.0}, {0.2, 0.2, 0.4}, "Fabric")}});
        const fs::path folder = library.paths.assetItems / "chair_a";
        AssetGlbManifestRead manifest = readAssetGlbManifest(folder);
        requireOk(manifest.status);
        if (oldConverter) {
            manifest.manifest.converterVersion = kAssetGlbConverterVersion - 1;
        } else {
            std::ofstream(folder / "asset.nothing", std::ios::binary) << "another model";
            manifest.manifest.sourceFile = "asset.nothing";
            manifest.manifest.sourceHash = std::string(16, '1');
        }
        requireOk(writeAssetGlbManifest(folder, manifest.manifest));
        BuildPlan plan;
        FloorBuild floor;
        floor.id = "f1";
        ItemBuild item;
        item.id = "i1";
        item.asset = "chair_a";
        ItemBuild second = item;
        second.id = "i2";
        floor.items = {item, second};
        plan.floors = {floor};
        Steps f(plan, library);
        requireOk(runStep("items", f.context));
        // Said once for the asset, and the old file is still used.
        REQUIRE(f.context.problems.size() == 1);
        CHECK(f.context.problems[0].code == "asset_glb_stale");
        CHECK(f.context.problems[0].severity == BuildSeverity::Warning);
        CHECK(f.context.scene.instances.size() == 2);
    }
}

TEST_CASE("the hash of an asset's source file is kept between builds until the file changes", "[core][native][items][assets][kept]") {
    Library library("placed-source-kept");
    library.add("chair_a", {{"seat", boxMesh({-0.2, -0.2, 0.0}, {0.2, 0.2, 0.4}, "Fabric")}});
    const fs::path folder = library.paths.assetItems / "chair_a";
    std::ofstream(folder / "asset.nothing", std::ios::binary) << "a model";
    AssetGlbManifestRead manifest = readAssetGlbManifest(folder);
    requireOk(manifest.status);
    manifest.manifest.sourceFile = "asset.nothing";
    const FileHash source = sha256OfFile(folder / "asset.nothing");
    requireOk(source.status);
    manifest.manifest.sourceHash = source.sha256.substr(0, 16);
    requireOk(writeAssetGlbManifest(folder, manifest.manifest));
    BuildPlan plan;
    FloorBuild floor;
    floor.id = "f1";
    ItemBuild item;
    item.id = "i1";
    item.asset = "chair_a";
    floor.items = {item};
    plan.floors = {floor};
    const fs::path project = library.dir.path() / "Project";
    const fs::path kept = project / std::string(kBuildFolderName) / std::string(kExportWorkFolder) / "sources_items.bin";
    const auto build = [&] {
        Steps f(plan, library);
        f.input.projectFolder = project;
        requireOk(runStep("items", f.context));
        CHECK(f.context.scene.instances.size() == 1);
        return f.context.problems.size();
    };
    CHECK(build() == 0);
    REQUIRE(fs::exists(kept));
    const auto written = fs::last_write_time(kept);
    CHECK(build() == 0);
    CHECK(fs::last_write_time(kept) == written);
    std::ofstream(kept, std::ios::binary) << "broken";
    CHECK(build() == 0);
    // Another source is noticed although its hash was kept.
    std::ofstream(folder / "asset.nothing", std::ios::binary) << "another model";
    CHECK(build() == 1);
}

TEST_CASE("placements of one asset share its meshes and a walk through one has its own", "[core][native][items][assets]") {
    Library library("placed-shared");
    library.add("chair_a", {{"seat", boxMesh({-0.2, -0.2, 0.0}, {0.2, 0.2, 0.4}, "Fabric")}, {"back", boxMesh({-0.2, 0.1, 0.4}, {0.2, 0.2, 0.9}, "Fabric")}});
    BuildPlan plan;
    NativeBuildInput input;
    input.plan = &plan;
    input.library = library.paths;
    NativeBuildContext context;
    context.input = &input;
    nativesteps::AssetPlacement chair;
    chair.asset = "chair_a";
    chair.object = "chair";
    nativesteps::AssetPlacement open = chair;
    open.object = "open";
    open.walkThrough = true;
    nativesteps::AssetPlacement third = chair;
    third.object = "third";
    nativesteps::AssetPlacer together(context, "items");
    together.prefetch({chair, open, third});
    together.shareAll({chair, open, third});
    for (const auto& p : {chair, open, third}) CHECK(together.place(p));
    REQUIRE(context.scene.meshes.size() == 4);
    for (const NativeMesh& mesh : context.scene.meshes) CHECK_FALSE(mesh.positions.empty());

    // The same as placing them one by one.
    NativeBuildContext single;
    single.input = &input;
    nativesteps::AssetPlacer alone(single, "items");
    for (const auto& p : {chair, open, third}) CHECK(alone.place(p));
    REQUIRE(single.scene.meshes.size() == context.scene.meshes.size());
    for (std::size_t i = 0; i < single.scene.meshes.size(); ++i) {
        CHECK(single.scene.meshes[i].name == context.scene.meshes[i].name);
        CHECK(single.scene.meshes[i].hash == context.scene.meshes[i].hash);
    }
    REQUIRE(single.scene.instances.size() == context.scene.instances.size());
    for (std::size_t i = 0; i < single.scene.instances.size(); ++i) CHECK(single.scene.instances[i].mesh == context.scene.instances[i].mesh);
}

TEST_CASE("an item given another material shows it and the same item beside it keeps its own", "[core][native][items][assets]") {
    Library library("placed-look");
    library.add("chair_a", {{"seat", boxMesh({-0.2, -0.2, 0.0}, {0.2, 0.2, 0.4}, "Fabric")}, {"legs", boxMesh({-0.1, -0.1, 0.0}, {0.1, 0.1, 0.2}, "Metal")}});
    makeMaterialOnDisk(library.paths, "walnut", "Walnut", {}, {}, true, true);
    BuildPlan plan;
    FloorBuild floor;
    floor.id = "f1";
    ItemBuild own;
    own.id = "i1";
    own.asset = "chair_a";
    ItemBuild changed = own;
    changed.id = "i2";
    changed.location = {2.0, 0.0, 0.0};
    changed.materials = {{"Fabric", "walnut", "Furniture_Walnut"}};
    floor.items = {own, changed};
    plan.floors = {floor};
    Steps f(plan, library);
    requireOk(runStep("items", f.context));
    CHECK(f.context.problems.empty());
    CHECK(f.context.counts.items == 2);
    const NativeScene& scene = f.context.scene;
    REQUIRE(scene.instances.size() == 4);
    std::map<std::string, const NativeInstance*> byObject;
    for (const NativeInstance& i : scene.instances) byObject[i.object] = &i;
    const NativeInstance& plainSeat = *byObject.at("chair_a_i1_seat");
    const NativeInstance& walnutSeat = *byObject.at("chair_a_i2_seat");
    CHECK(plainSeat.materials == std::vector<std::string>{"asset:chair_a:Fabric"});
    CHECK(walnutSeat.materials == std::vector<std::string>{"asset:chair_a:library:walnut"});
    // The variant has a mesh of its own, so an engine that keeps materials on the mesh shows both chairs right.
    CHECK(plainSeat.mesh != walnutSeat.mesh);
    CHECK(scene.meshes[plainSeat.mesh].name != scene.meshes[walnutSeat.mesh].name);
    CHECK(scene.meshes[plainSeat.mesh].submeshes[0].slot == "ChairA_Fabric");
    CHECK(scene.meshes[walnutSeat.mesh].submeshes[0].slot == "ChairA_Furniture_Walnut");
    // The legs are the same in both, so they stay one mesh.
    CHECK(byObject.at("chair_a_i1_legs")->mesh == byObject.at("chair_a_i2_legs")->mesh);
    const NativeMaterial* walnut = materialNamed(scene, "asset:chair_a:library:walnut");
    REQUIRE(walnut != nullptr);
    CHECK(walnut->library == "walnut");
    CHECK(walnut->roughness == 1.0f);
    CHECK(walnut->textures.size() == 5);
    // Walnut is no glass, so its opacity map cuts it out and the mesh stays solid for an engine.
    CHECK(walnut->alpha == NativeAlpha::Mask);
    CHECK_FALSE(scene.meshes[walnutSeat.mesh].translucent);

    const ExportAssembly assembly = nativeSceneToAssembly(scene, {});
    std::set<std::vector<std::string>> shown;
    for (const AssemblyComponent& c : assembly.components) shown.insert(c.materials);
    CHECK(shown.count({"asset:chair_a:Fabric"}) == 1);
    CHECK(shown.count({"asset:chair_a:library:walnut"}) == 1);
}

TEST_CASE("a material choice saved without the number of a repeated name still finds its slot", "[core][native][items][assets]") {
    Library library("placed-number");
    library.add("pot", {{"pot", boxMesh({-0.1, -0.1, 0.0}, {0.1, 0.1, 0.2}, "Clay.001")}});
    makeMaterialOnDisk(library.paths, "walnut", "Walnut");
    LibraryAssetVariant variant;
    variant.materials = {{"Clay", "walnut"}};
    const GlbRead read = readLibraryAsset(library.paths, "pot", variant);
    requireOk(read.status);
    REQUIRE(read.scene.instances.size() == 1);
    CHECK(read.scene.instances[0].materials == std::vector<std::string>{"library:walnut"});
}

TEST_CASE("a material that cannot be loaded leaves the asset its own with a warning", "[core][native][items][assets]") {
    Library library("placed-lost-look");
    library.add("pot", {{"pot", boxMesh({-0.1, -0.1, 0.0}, {0.1, 0.1, 0.2}, "Clay")}});
    BuildPlan plan;
    FloorBuild floor;
    floor.id = "f1";
    ItemBuild item;
    item.id = "i1";
    item.asset = "pot";
    item.materials = {{"Clay", "gone", "Furniture_Gone"}};
    floor.items = {item};
    plan.floors = {floor};
    Steps f(plan, library);
    requireOk(runStep("items", f.context));
    REQUIRE(f.context.scene.instances.size() == 1);
    CHECK(f.context.scene.instances[0].materials == std::vector<std::string>{"asset:pot:Clay"});
    REQUIRE(f.context.problems.size() == 1);
    CHECK(f.context.problems[0].code == "material_failed");
    CHECK(f.context.problems[0].severity == BuildSeverity::Warning);
}

TEST_CASE("a furniture material named Glass never shows on the building's own glass", "[core][native][assets][materials]") {
    NativeScene scene;
    scene.building = "House";
    NativeMaterial lamp = plainMaterial("asset:lamp:Glass", "Glass");
    NativeMaterial glass = plainMaterial("Glass", "Glass");
    glass.alpha = NativeAlpha::Blend;
    scene.materials = {lamp, glass};
    NativeMesh pane = boxMesh({0, 0, 0}, {1, 0.01, 1}, "Glass");
    setMeshHash(pane);
    NativeMesh shade = boxMesh({0, 0, 0}, {0.2, 0.2, 0.2}, "Glass");
    setMeshHash(shade);
    NativeInstance window;
    window.mesh = addSceneMesh(scene, pane);
    window.object = "f1_o1_Window";
    NativeInstance placedLamp;
    placedLamp.mesh = addSceneMesh(scene, shade);
    placedLamp.object = "lamp_i1";
    placedLamp.materials = {"asset:lamp:Glass"};
    placedLamp.library = NativeLibrarySource{"lamp", "", ""};
    scene.instances = {placedLamp, window};

    const SceneMaterials shown(scene);
    CHECK(shown.ofSlot("Glass") == 1);
    CHECK(shown.ofInstance(window, scene.meshes[window.mesh], 0) == 1);
    CHECK(shown.ofInstance(placedLamp, scene.meshes[placedLamp.mesh], 0) == 0);
    CHECK(shown.ofMesh(placedLamp.mesh, 0) == 0);
    CHECK(shown.seesThrough(1));
    CHECK(shown.ofSlot("Nothing") == SceneMaterials::kNone);

    for (const bool extras : {true, false}) {
        GlbWriteOptions options;
        options.extras = extras;
        const GlbBytes bytes = writeGlbToMemory(scene, options);
        requireOk(bytes.status);
        const nlohmann::json json = glbJson(bytes.bytes);
        for (const nlohmann::json& node : json.at("nodes")) {
            const nlohmann::json& prim = json.at("meshes")[node.at("mesh").get<std::size_t>()].at("primitives")[0];
            const std::string name = json.at("materials")[prim.at("material").get<std::size_t>()].at("name");
            CHECK(name == (node.at("name") == "f1_o1_Window" ? "Glass" : "asset:lamp:Glass"));
        }
    }
}

TEST_CASE("a plain file shows two placements of one mesh in their own materials without storing it twice", "[core][native][glb][materials]") {
    TempDir dir("placed-restyled");
    const NativeScene scene = sampleScene(dir.path());
    GlbWriteOptions options;
    options.extras = false;
    const GlbBytes bytes = writeGlbToMemory(scene, options);
    requireOk(bytes.status);
    const nlohmann::json json = glbJson(bytes.bytes);
    // Two meshes, and one more entry for the wall that shows white_trim on its first slot.
    REQUIRE(json.at("meshes").size() == 3);
    const auto nameOn = [&](const std::string& object, std::size_t primitive) {
        for (const nlohmann::json& node : json.at("nodes")) {
            if (node.at("name") != object) continue;
            const nlohmann::json& prim = json.at("meshes")[node.at("mesh").get<std::size_t>()].at("primitives")[primitive];
            return json.at("materials")[prim.at("material").get<std::size_t>()].at("name").get<std::string>();
        }
        return std::string();
    };
    CHECK(nameOn("f1_w1_Wall", 0) == "brick_red");
    CHECK(nameOn("f1_w2_Wall", 0) == "white_trim");
    CHECK(nameOn("f1_w2_Wall", 1) == "white_trim");
    const nlohmann::json& first = json.at("meshes")[0].at("primitives")[0];
    const nlohmann::json& again = json.at("meshes")[2].at("primitives")[0];
    CHECK(first.at("attributes") == again.at("attributes"));
    CHECK(first.at("indices") == again.at("indices"));
}

TEST_CASE("placements of one mesh with other materials or tags are components of their own", "[core][native][assembly]") {
    TempDir dir("placed-components");
    NativeScene scene = sampleScene(dir.path());
    scene.instances[2].opening.reset();
    // One door looks inside, the other outside: the tag of the first must not decide for both.
    NativeInstance second = scene.instances[2];
    second.object = "f1_o2_Door";
    second.id = "o2";
    second.tags = {"Plynth.Inside"};
    scene.instances.push_back(second);
    const ExportAssembly assembly = nativeSceneToAssembly(scene, {});
    int walls = 0;
    int doors = 0;
    for (const AssemblyComponent& c : assembly.components) {
        CHECK(c.kind == AssemblyComponentKind::Mesh);
        if (c.group == "shell") ++walls;
        if (c.group == "openings") ++doors;
    }
    CHECK(walls == 2);
    CHECK(doors == 2);
    for (const AssemblyMesh& m : assembly.meshes) {
        if (m.id.rfind("library:chair_oak", 0) == 0) CHECK(m.role == AssemblyMeshRole::Library);
    }
    CHECK(std::any_of(assembly.meshes.begin(), assembly.meshes.end(), [](const AssemblyMesh& m) { return m.role == AssemblyMeshRole::Library; }));
}

TEST_CASE("a grating of the catalog is cut out, glass is blended and an even map becomes a number", "[core][native][materials]") {
    TempDir dir("placed-opacity");
    const auto materialWith = [&](const std::string& name, const cv::Mat& picture) {
        const fs::path file = dir.path() / (name + ".png");
        REQUIRE(nativepictures::writePicture(file, picture));
        NativeMaterial m = plainMaterial(name, name);
        m.library = name;
        LibraryTexture t;
        t.file = file;
        t.role = "opacity";
        m.textures = {t};
        return m;
    };
    cv::Mat holes(8, 8, CV_8UC1, cv::Scalar(0));
    holes.colRange(4, 8).setTo(255);
    NativeMaterial grating = materialWith("grating", holes);
    nativeglb::setLibraryOpacity(grating, false);
    CHECK(grating.alpha == NativeAlpha::Mask);
    CHECK(grating.alphaCutoff == 0.5f);
    CHECK(grating.textures.size() == 1);
    NativeMaterial glass = materialWith("glass", holes);
    nativeglb::setLibraryOpacity(glass, true);
    CHECK(glass.alpha == NativeAlpha::Blend);
    NativeMaterial film = materialWith("film", cv::Mat(8, 8, CV_8UC1, cv::Scalar(51)));
    nativeglb::setLibraryOpacity(film, false);
    CHECK(film.alpha == NativeAlpha::Blend);
    CHECK(film.baseColour[3] == Approx(0.2f));
    CHECK(film.textures.empty());
    NativeMaterial board = materialWith("board", cv::Mat(8, 8, CV_8UC1, cv::Scalar(255)));
    nativeglb::setLibraryOpacity(board, false);
    CHECK(board.alpha == NativeAlpha::Opaque);
}

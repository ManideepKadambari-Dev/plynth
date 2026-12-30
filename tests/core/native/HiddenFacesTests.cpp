#include "../SchemaSupport.h"
#include "../TestSupport.h"
#include "NativeTestScene.h"
#include "StepTestSupport.h"

#include "native/steps/HiddenFaces.h"

#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/Project.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// The faces of boxMesh in the order it makes them, two triangles each.
const char* const kFaces[6] = {"bottom", "top", "front", "right", "back", "left"};

// A scene with one opaque material, one of glass and one with cut-outs.
NativeScene emptyScene()
{
    NativeScene scene;
    scene.building = "Boxes";
    scene.materials = {plainMaterial("Solid", "Solid"), plainMaterial("Pane", "Pane"), plainMaterial("Leaves", "Leaves")};
    for (std::size_t m = 0; m < scene.materials.size(); ++m) scene.materials[m].hash = std::string(40, static_cast<char>('a' + m));
    scene.materials[1].alpha = NativeAlpha::Blend;
    scene.materials[2].alpha = NativeAlpha::Mask;
    scene.floors = {NativeFloor{"f1", "Ground", 0.0, 3.0}};
    return scene;
}

// Puts a mesh in a scene as one object of a kind and gives the number of its instance.
std::size_t place(NativeScene& scene, NativeMesh mesh, const std::string& kind, double x = 0.0, double y = 0.0, double z = 0.0)
{
    const std::string name = "Object_" + std::to_string(scene.instances.size());
    mesh.name = name;
    mesh.uvs.assign(1, std::vector<Float2>(mesh.positions.size()));
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        const Float3 p = mesh.positions[i];
        mesh.uvs[0][i] = Float2{p.x + p.z, p.y + 2.0f * p.z};
    }
    setMeshHash(mesh);
    NativeInstance instance;
    instance.mesh = addSceneMesh(scene, std::move(mesh));
    instance.object = name;
    instance.kind = kind;
    instance.id = "x" + std::to_string(scene.instances.size());
    instance.floor = "f1";
    instance.group = kind == "item" ? "props" : "shell";
    instance.transform[12] = x;
    instance.transform[13] = y;
    instance.transform[14] = z;
    scene.instances.push_back(std::move(instance));
    return scene.instances.size() - 1;
}

std::size_t box(NativeScene& scene, Vec3 low, Vec3 high, const std::string& kind, const std::string& slot = "Solid")
{
    return place(scene, boxMesh(low, high, slot), kind);
}

// The hidden box faces as (instance, face name). A face counts when both its triangles are hidden, and never only one is.
std::vector<std::pair<int, std::string>> hiddenOf(const NativeScene& scene, const nativehidden::HiddenFacesOptions& options = {})
{
    std::vector<std::pair<int, std::string>> names;
    const std::vector<std::vector<char>> hidden = nativehidden::findHiddenFaces(scene, options);
    REQUIRE(hidden.size() == scene.instances.size());
    for (std::size_t i = 0; i < hidden.size(); ++i) {
        for (std::size_t t = 0; t + 1 < hidden[i].size(); t += 2) {
            CHECK(hidden[i][t] == hidden[i][t + 1]);
            if (hidden[i][t] && hidden[i][t + 1]) names.emplace_back(static_cast<int>(i), kFaces[t / 2]);
        }
    }
    return names;
}

using Names = std::vector<std::pair<int, std::string>>;

// The hidden faces in words, for a failed check.
std::string inWords(const Names& names)
{
    std::string text;
    for (const auto& [instance, face] : names) text += std::to_string(instance) + " " + face + ", ";
    return text;
}

// A wall that ends inside another one: only that end is hidden.
void addWallIntoWall(NativeScene& scene, const std::string& slot = "Solid")
{
    box(scene, {0.0, -0.1, 0.0}, {2.0, 0.1, 3.0}, "walls", slot);
    box(scene, {1.9, -2.0, 0.0}, {2.1, 2.0, 3.0}, "walls");
}

}

TEST_CASE("a lone box has no hidden face", "[core][native][hidden]") {
    NativeScene scene = emptyScene();
    box(scene, {0, 0, 0}, {2, 0.2, 3}, "walls");
    CHECK(hiddenOf(scene).empty());
}

TEST_CASE("a wall end buried in another wall is hidden and nothing else of either", "[core][native][hidden]") {
    NativeScene scene = emptyScene();
    addWallIntoWall(scene);
    CHECK(hiddenOf(scene) == Names{{0, "right"}});
}

TEST_CASE("the underside of a floor on a larger slab is hidden and the slab's top stays", "[core][native][hidden]") {
    NativeScene scene = emptyScene();
    box(scene, {-1, -1, -0.2}, {5, 5, 0.0}, "slab");
    box(scene, {0, 0, 0.0}, {4, 4, 0.02}, "floor");
    CHECK(hiddenOf(scene) == Names{{1, "bottom"}});
}

TEST_CASE("a floor that reaches past its slab keeps its underside and hides the slab's top", "[core][native][hidden]") {
    NativeScene scene = emptyScene();
    box(scene, {0, 0, -0.2}, {3, 4, 0.0}, "slab");
    box(scene, {0, 0, 0.0}, {4, 4, 0.02}, "floor");
    CHECK(hiddenOf(scene) == Names{{0, "top"}});
}

TEST_CASE("walls and slabs both keep the faces that lie against each other", "[core][native][hidden]") {
    NativeScene scene = emptyScene();
    box(scene, {0, 0, 0}, {4, 0.2, 3.0}, "walls");
    box(scene, {0, 0, 3.0}, {4, 0.2, 3.2}, "slab");
    box(scene, {0, 0, 3.2}, {4, 0.2, 6.0}, "walls");
    CHECK(hiddenOf(scene).empty());

    NativeScene roofed = emptyScene();
    box(roofed, {0, 0, 0}, {4, 0.2, 3.0}, "walls");
    box(roofed, {0, 0, 3.0}, {4, 0.2, 3.2}, "roof");
    CHECK(hiddenOf(roofed) == Names{{0, "top"}, {1, "bottom"}});
}

TEST_CASE("faces further apart than the gap both stay", "[core][native][hidden]") {
    NativeScene scene = emptyScene();
    box(scene, {-1, -1, -0.2}, {5, 5, 0.0}, "slab");
    box(scene, {0, 0, 0.05}, {4, 4, 0.07}, "floor");
    CHECK(hiddenOf(scene).empty());
    nativehidden::HiddenFacesOptions wide;
    wide.gap = 0.06;
    CHECK(hiddenOf(scene, wide) == Names{{1, "bottom"}});
}

TEST_CASE("glass and cut-outs neither hide a face nor are hidden", "[core][native][hidden]") {
    for (const char* slot : {"Solid", "Pane", "Leaves"}) {
        INFO(slot);
        NativeScene scene = emptyScene();
        box(scene, {0, 0, -0.2}, {4, 4, 0.0}, "slab");
        box(scene, {0, 0, 0.0}, {4, 4, 0.02}, "floor", slot);
        if (std::string(slot) == "Solid") {
            CHECK(hiddenOf(scene) == Names{{0, "top"}, {1, "bottom"}});
        } else {
            CHECK(hiddenOf(scene).empty());
        }
    }
    // The material an instance chooses counts, not the one its slot names.
    NativeScene scene = emptyScene();
    box(scene, {0, 0, -0.2}, {4, 4, 0.0}, "slab");
    const std::size_t floor = box(scene, {0, 0, 0.0}, {4, 4, 0.02}, "floor");
    scene.instances[floor].materials = {"Pane"};
    CHECK(hiddenOf(scene).empty());
}

TEST_CASE("doors, columns and library parts hide nothing and lose nothing", "[core][native][hidden]") {
    for (const char* kind : {"window", "door", "column"}) {
        INFO(kind);
        NativeScene scene = emptyScene();
        box(scene, {0, 0, -0.2}, {4, 4, 0.0}, "slab");
        box(scene, {0, 0, 0.0}, {4, 4, 0.5}, kind);
        CHECK(hiddenOf(scene).empty());
    }
    NativeScene scene = emptyScene();
    box(scene, {0, 0, -0.2}, {4, 4, 0.0}, "slab");
    const std::size_t stair = box(scene, {0, 0, 0.0}, {4, 4, 0.5}, "stair");
    CHECK(hiddenOf(scene) == Names{{0, "top"}, {1, "bottom"}});
    scene.instances[stair].library = NativeLibrarySource{"straight_stair", "", "0123456789abcdef"};
    CHECK(hiddenOf(scene).empty());
}

TEST_CASE("a face inside a wall that is not closed stays", "[core][native][hidden]") {
    NativeScene scene = emptyScene();
    box(scene, {0.0, -0.1, 0.0}, {2.0, 0.1, 3.0}, "walls");
    NativeMesh open = boxMesh({1.9, -2.0, 0.0}, {2.1, 2.0, 3.0}, "Solid");
    // Without its bottom, the first two triangles.
    open.indices.erase(open.indices.begin(), open.indices.begin() + 6);
    open.submeshes[0].indexCount = 30;
    place(scene, std::move(open), "walls");
    CHECK(hiddenOf(scene).empty());
}

TEST_CASE("a narrow slot between two covers keeps the face under it", "[core][native][hidden]") {
    // The slot is 10 centimetres wide and lies between the sample points, which are 25 apart.
    NativeScene scene = emptyScene();
    box(scene, {0, 0, -0.2}, {4, 4, 0.0}, "slab");
    box(scene, {0, 0, 0.0}, {1.7, 4, 0.02}, "floor");
    box(scene, {1.8, 0, 0.0}, {4, 4, 0.02}, "floor");
    INFO(inWords(hiddenOf(scene)));
    CHECK(hiddenOf(scene) == Names{{1, "bottom"}, {2, "bottom"}});

    NativeScene shut = emptyScene();
    box(shut, {0, 0, -0.2}, {4, 4, 0.0}, "slab");
    box(shut, {0, 0, 0.0}, {1.8, 4, 0.02}, "floor");
    box(shut, {1.8, 0, 0.0}, {4, 4, 0.02}, "floor");
    // The two pieces also hide the ends they press against each other.
    CHECK(hiddenOf(shut) == Names{{0, "top"}, {1, "bottom"}, {1, "right"}, {2, "bottom"}, {2, "left"}});
}

TEST_CASE("an item loses the face that lies completely on the building", "[core][native][hidden][items]") {
    NativeScene scene = emptyScene();
    box(scene, {-1, -1, -0.2}, {3, 3, 0.0}, "slab");
    box(scene, {0, 0, 0.0}, {1, 1, 1}, "item");
    box(scene, {1.2, 0, 0.01}, {2.2, 1, 1.01}, "item"); // a centimetre above the slab
    box(scene, {2.5, 0, 0.0}, {3.5, 1, 1}, "item");     // half over the edge
    box(scene, {0, 1.5, 0.0}, {1, 2.5, 1}, "item", "Pane");
    CHECK(hiddenOf(scene) == Names{{1, "bottom"}});

    NativeScene wall = emptyScene();
    box(wall, {0, 0, 0}, {4, 0.2, 3}, "walls");
    box(wall, {1, -0.05, 1}, {2, 0.0, 2}, "item");
    CHECK(hiddenOf(wall) == Names{{1, "back"}});
}

TEST_CASE("an open item and one turned inside out keep every face", "[core][native][hidden][items]") {
    NativeScene scene = emptyScene();
    box(scene, {-1, -1, -0.2}, {3, 3, 0.0}, "slab");
    NativeMesh open = boxMesh({0, 0, 0}, {1, 1, 1}, "Solid");
    // Without its top, the third and fourth triangle.
    open.indices.erase(open.indices.begin() + 6, open.indices.begin() + 12);
    open.submeshes[0].indexCount = 30;
    place(scene, std::move(open), "item");
    NativeMesh turned = boxMesh({1.5, 0, 0}, {2.5, 1, 1}, "Solid");
    for (std::size_t k = 0; k + 2 < turned.indices.size(); k += 3) std::swap(turned.indices[k + 1], turned.indices[k + 2]);
    place(scene, std::move(turned), "item");
    CHECK(hiddenOf(scene).empty());
}

TEST_CASE("two pieces of floor cover an item across their seam unless there is a gap", "[core][native][hidden][items]") {
    for (const double edge : {0.5, 0.53}) {
        INFO(edge);
        NativeScene scene = emptyScene();
        box(scene, {-2, -2, -0.2}, {0.5, 4, 0.0}, "floor");
        box(scene, {edge, -2, -0.2}, {4, 4, 0.0}, "floor");
        box(scene, {0, 0, 0}, {1, 1, 1}, "item");
        const Names found = hiddenOf(scene);
        const bool underside = std::find(found.begin(), found.end(), std::pair<int, std::string>{2, "bottom"}) != found.end();
        CHECK(underside == (edge == 0.5));
    }
}

TEST_CASE("the hidden faces go and are counted for every placement", "[core][native][hidden]") {
    NativeScene scene = emptyScene();
    addWallIntoWall(scene);
    const nativehidden::HiddenFacesRemoved removed = nativehidden::removeHiddenFaces(scene);
    CHECK(removed.faces == 1);
    CHECK(removed.triangles == 2);
    CHECK(removed.walls.size() == 2);
    REQUIRE(scene.meshes.size() == 2);
    CHECK(meshTriangles(scene.meshes[scene.instances[0].mesh]) == 10);
    CHECK(meshTriangles(scene.meshes[scene.instances[1].mesh]) == 12);
    // The wall is as large as before, and every mesh has the hash of what it holds now.
    CHECK(scene.meshes[scene.instances[0].mesh].boundsMax.x == 2.0f);
    for (const NativeMesh& mesh : scene.meshes) CHECK(mesh.hash == meshContentHash(mesh));
    // Nothing is left to find.
    const NativeScene after = scene;
    CHECK(nativehidden::removeHiddenFaces(scene).triangles == 0);
    CHECK(scene == after);
}

TEST_CASE("a shared mesh loses only what is hidden in every placement and stays shared", "[core][native][hidden]") {
    const auto sceneOf = [](double secondHeight) {
        NativeScene scene = emptyScene();
        box(scene, {-1, -1, -0.2}, {5, 5, 0.0}, "slab");
        const NativeMesh stool = boxMesh({0, 0, 0}, {0.5, 0.5, 0.5}, "Solid");
        place(scene, stool, "item");
        place(scene, stool, "item", 2.0, 2.0, secondHeight);
        return scene;
    };
    NativeScene both = sceneOf(0.0);
    REQUIRE(both.instances[1].mesh == both.instances[2].mesh);
    const nativehidden::HiddenFacesRemoved removed = nativehidden::removeHiddenFaces(both);
    CHECK(removed.faces == 2);
    CHECK(removed.triangles == 4);
    CHECK(both.instances[1].mesh == both.instances[2].mesh);
    CHECK(meshTriangles(both.meshes[both.instances[1].mesh]) == 10);

    NativeScene one = sceneOf(0.75);
    const NativeScene before = one;
    CHECK(nativehidden::removeHiddenFaces(one).triangles == 0);
    CHECK(one == before);
}

TEST_CASE("an engine link keeps every face of a library asset and a kit those of the walls it replaces", "[core][native][hidden]") {
    NativeScene scene = emptyScene();
    box(scene, {-1, -1, -0.2}, {5, 5, 0.0}, "slab");
    const std::size_t stool = box(scene, {0, 0, 0}, {1, 1, 1}, "item");
    scene.instances[stool].library = NativeLibrarySource{"stool", "", "0123456789abcdef"};
    CHECK(hiddenOf(scene) == Names{{1, "bottom"}});
    nativehidden::HiddenFacesOptions link;
    link.keepLibrary = true;
    CHECK(hiddenOf(scene, link).empty());

    NativeScene walls = emptyScene();
    addWallIntoWall(walls);
    nativehidden::HiddenFacesOptions kit;
    kit.keepKinds = {"walls"};
    CHECK(hiddenOf(walls, kit).empty());
}

TEST_CASE("a mesh that would lose every face keeps them", "[core][native][hidden]") {
    NativeScene scene = emptyScene();
    box(scene, {0, 0, 0}, {4, 0.2, 3}, "walls");
    box(scene, {1, 0.05, 1}, {2, 0.15, 2}, "walls");
    CHECK(hiddenOf(scene).size() == 6);
    const NativeScene before = scene;
    CHECK(nativehidden::removeHiddenFaces(scene).triangles == 0);
    CHECK(scene == before);
}

TEST_CASE("a slot that lost its last face goes with the material chosen for it", "[core][native][hidden]") {
    NativeScene scene = emptyScene();
    box(scene, {-1, -1, -0.2}, {5, 5, 0.0}, "slab");
    nativekit::Soup soup;
    const NativeMesh whole = boxMesh({0, 0, 0}, {1, 1, 1}, "Solid");
    for (std::size_t k = 0; k + 2 < whole.indices.size(); k += 3) {
        soup.triangle(nativekit::toVec(whole.positions[k]), nativekit::toVec(whole.positions[k + 1]), nativekit::toVec(whole.positions[k + 2]),
                      k < 6 ? "Foot" : "Solid");
    }
    const std::size_t item = place(scene, soup.take("item"), "item");
    scene.materials.push_back(plainMaterial("Foot", "Foot"));
    scene.materials.push_back(plainMaterial("Red", "Red"));
    scene.instances[item].materials = {"Foot", "Red"};
    CHECK(nativehidden::removeHiddenFaces(scene).triangles == 2);
    const NativeMesh& mesh = scene.meshes[scene.instances[item].mesh];
    CHECK(meshSlotNames(mesh) == std::vector<std::string>{"Solid"});
    CHECK(scene.instances[item].materials == std::vector<std::string>{"Red"});
}

TEST_CASE("every storey of a tower loses the same faces and shares its meshes", "[core][native][hidden]") {
    NativeScene scene = emptyScene();
    const NativeMesh along = boxMesh({0.0, -0.1, 0.0}, {2.0, 0.1, 3.0}, "Solid");
    const NativeMesh across = boxMesh({1.9, -2.0, 0.0}, {2.1, 2.0, 3.0}, "Solid");
    for (int storey = 0; storey < 60; ++storey) {
        place(scene, along, "walls", 0.0, 0.0, storey * 3.25);
        place(scene, across, "walls", 0.0, 0.0, storey * 3.25);
    }
    REQUIRE(scene.meshes.size() == 2);
    const nativehidden::HiddenFacesRemoved removed = nativehidden::removeHiddenFaces(scene);
    CHECK(removed.faces == 60);
    CHECK(removed.triangles == 120);
    CHECK(scene.meshes.size() == 2);
}

namespace {

// A project whose build file holds a wall that ends inside another one.
struct WallExport {
    explicit WallExport(const std::string& tag) : dir(tag)
    {
        project = makeNewProject();
        project.settings.name = "Boxes";
        NativeScene scene = emptyScene();
        addWallIntoWall(scene);
        fs::create_directories(buildFolder(dir.path()));
        requireOk(writeGlb(scene, buildFolder(dir.path()) / std::string(kBuildGlbFileName)));
    }

    ExportRequest request() const
    {
        ExportRequest r;
        r.projectFolder = dir.path();
        r.project = project;
        r.reuse = false;
        r.settings.force = true;
        return r;
    }

    TempDir dir;
    Project project;
};

}

TEST_CASE("an export removes hidden faces unless it is asked to keep them", "[core][native][hidden][export]") {
    WallExport f("hidden-export");
    const ExportReport report = runExport(f.request());
    requireOk(report.status);
    CHECK(report.budget.hiddenFacesRemoved == 1);
    CHECK(report.budget.hiddenTrianglesRemoved == 2);
    CHECK(report.triangles == 22);
    const nlohmann::json written = nlohmann::json::parse(readTextFile(report.reportFile));
    CHECK(written["budget"]["hidden_faces_removed"] == 1);
    CHECK(written["budget"]["hidden_triangles_removed"] == 2);
    CHECK(written["budget"]["drawn_triangles"] == 22);

    ExportRequest keep = f.request();
    keep.settings.shaping.removeHiddenFaces = false;
    const ExportReport kept = runExport(keep);
    requireOk(kept.status);
    CHECK(kept.budget.hiddenFacesRemoved == 0);
    CHECK(kept.budget.hiddenTrianglesRemoved == 0);
    CHECK(kept.triangles == 24);
}

TEST_CASE("a check only run and rooms apart remove the same hidden faces", "[core][native][hidden][export]") {
    WallExport f("hidden-export-modes");
    ExportRequest check = f.request();
    check.settings.write = false;
    const ExportReport checked = runExport(check);
    requireOk(checked.status);
    CHECK(checked.budget.hiddenFacesRemoved == 1);
    CHECK(checked.triangles == 22);

    ExportRequest rooms = f.request();
    rooms.settings.shaping.splitInterior = true;
    const ExportReport apart = runExport(rooms);
    requireOk(apart.status);
    CHECK(apart.budget.hiddenTrianglesRemoved == 2);
    CHECK(apart.triangles == 22);
}

TEST_CASE("two link exports of one building name their meshes the same after the removal", "[core][native][hidden][export][link]") {
    WallExport f("hidden-export-link");
    const auto meshesOf = [&](const char* folder) {
        ExportRequest r = f.request();
        r.settings.profile = ExportProfile::Unreal;
        r.outputFolder = f.dir.path() / folder;
        r.project.settings.budget.farProxy.chosen = true;
        r.project.settings.budget.farProxy.enabled = false;
        const ExportReport report = runExport(r);
        requireOk(report.status);
        CHECK(report.budget.hiddenTrianglesRemoved == 2);
        std::set<std::string> names;
        for (const auto& entry : fs::directory_iterator(r.outputFolder / "Meshes")) names.insert(entry.path().filename().string());
        return names;
    };
    const std::set<std::string> first = meshesOf("one");
    CHECK(first.size() >= 2);
    CHECK(first == meshesOf("two"));
}

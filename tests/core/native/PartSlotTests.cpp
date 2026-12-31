#include "NativeTestScene.h"
#include "StepTestSupport.h"
#include "../SchemaSupport.h"
#include "../SquareFixtures.h"

#include "native/steps/JoinMeshes.h"
#include "native/steps/PartFaces.h"

#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/native/GlbReader.h>
#include <plynth/core/native/NativePartSlots.h>
#include <plynth/core/native/SceneMaterials.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <set>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;
using Catch::Approx;

namespace {

PartMatch wallSide(const Id& wall, WallSide side)
{
    PartMatch m;
    m.wall = wall;
    m.side = side;
    return m;
}

PartMatch roofPlane(int face)
{
    PartMatch m;
    m.roofFace = face;
    return m;
}

// The square house with a room, a door in its first wall and two equal windows in the third.
Project house()
{
    Project p = squareProjectWithWalls();
    p.settings.name = "House";
    Room r;
    r.id = "r1";
    r.walls = {"w1", "w2", "w3", "w4"};
    p.plan.floors[0].rooms = {r};
    Opening door = doorOn("w1", 2.0);
    door.id = "o1";
    door.autoFrame = false;
    Opening window = doorOn("w3", 1.2);
    window.id = "o2";
    window.type = OpeningType::Window;
    window.sill = 0.9;
    window.height = 1.2;
    window.autoFrame = false;
    Opening second = window;
    second.id = "o3";
    second.offset = 2.8;
    p.plan.floors[0].openings = {door, window, second};
    return p;
}

std::set<std::string> namesOf(const std::vector<UsedPartSlot>& slots)
{
    std::set<std::string> out;
    for (const UsedPartSlot& s : slots) out.insert(s.name);
    return out;
}

// Two equal window frames in one scene.
NativeScene twoFrames()
{
    NativeScene scene;
    scene.building = "House";
    scene.floors = {NativeFloor{"f1", "Ground", 0.0, 3.0}};
    scene.materials = {plainMaterial("Frame", "Frame"), plainMaterial("Glass", "Glass")};
    NativeMesh frame = boxMesh({-0.5, -0.05, 0}, {0.5, 0.05, 1.2}, "Frame");
    frame.name = "House_f1_o2_Window";
    setMeshHash(frame);
    NativeInstance first;
    first.mesh = addSceneMesh(scene, frame);
    first.object = "f1_o2_Window";
    first.kind = "window";
    first.id = "o2";
    first.floor = "f1";
    first.group = "openings";
    NativeInstance second = first;
    second.object = "f1_o3_Window";
    second.id = "o3";
    second.transform[12] = 1.6;
    scene.instances = {first, second};
    return scene;
}

}

TEST_CASE("a wall face is told by the line it stands on, a reveal by its opening and a level face is a top", "[core][native][partslots]") {
    BuildPlan plan = openingPlan();
    WallSolid solid;
    // The wall w1 from x = 0 to 4, 0.2 m thick round y = 0, anticlockwise, with its right side at y = -0.1.
    solid.outline.points = {{0, -0.1}, {4, -0.1}, {4, 0.1}, {0, 0.1}};
    const auto edge = [](std::optional<WallSide> side) {
        WallEdge e;
        e.wall = "w1";
        e.side = side;
        return e;
    };
    solid.outline.edges = {edge(WallSide::Right), edge(std::nullopt), edge(WallSide::Left), edge(std::nullopt)};
    solid.height = 3.0;
    plan.floors[0].wallSolids = {solid};
    PartMatch top;
    top.top = true;
    const nativekit::PartFaces faces(plan, "walls", "f1", -1, {wallSide("w1", WallSide::Left), wallSide("w1", WallSide::Right), top});
    CHECK(faces.entryOf({0, -0.1, 0}, {1, -0.1, 0}, {1, -0.1, 1}, "Exterior_Wall") == 1);
    CHECK(faces.entryOf({1, 0.1, 0}, {0, 0.1, 0}, {0, 0.1, 1}, "Exterior_Wall") == 0);
    CHECK(faces.entryOf({0, -0.1, 3}, {4, -0.1, 3}, {4, 0.1, 3}, "Wall_Top") == 2);
    // The end face looks into no room, so it goes with the left side.
    CHECK(faces.entryOf({4, -0.1, 0}, {4, 0.1, 0}, {4, 0.1, 3}, "Wall_Top") == 0);
    // The jamb of the door at x = 1.5 and its head at 2.1 m.
    CHECK(faces.entryOf({1.5, 0.1, 0}, {1.5, -0.1, 0}, {1.5, -0.1, 2.1}, "Reveal") == 0);
    CHECK(faces.entryOf({1.5, -0.1, 2.1}, {1.5, 0.1, 2.1}, {2.5, 0.1, 2.1}, "Reveal") == 0);
    // A bevel at the corner of the right side and the end, turned 45 degrees, takes one of the two.
    CHECK(faces.entryOf({3.99, -0.1, 0}, {4.0, -0.09, 0}, {4.0, -0.09, 3}, "Exterior_Wall") >= 0);
}

TEST_CASE("each plane of a roof is told from the others, bevels included", "[core][native][partslots]") {
    BuildPlan plan;
    FloorBuild floor;
    floor.id = "f1";
    RoofBuild roof;
    roof.index = 2;
    // Two slopes of 45 degrees that meet in a ridge at y = 0, z = 5.
    RoofFace south;
    south.outline = {{0, -2, 3}, {4, -2, 3}, {4, 0, 5}, {0, 0, 5}};
    RoofFace north;
    north.outline = {{4, 2, 3}, {0, 2, 3}, {0, 0, 5}, {4, 0, 5}};
    RoofFace edge;
    edge.part = RoofPart::Edge;
    edge.outline = {{0, -2, 2.8}, {4, -2, 2.8}, {4, -2, 3}, {0, -2, 3}};
    roof.faces = {south, north, edge};
    floor.roofs = {roof};
    plan.floors = {floor};
    PartMatch fascia;
    fascia.slot = "Fascia";
    CHECK(nativekit::roofIndexOf("f1_Roof_02") == 2);
    CHECK(nativekit::roofIndexOf("f1_Walls") == -1);
    const nativekit::PartFaces faces(plan, "roof", "f1", 2, {roofPlane(0), roofPlane(1), fascia});
    CHECK(faces.entryOf({0, -2, 3}, {4, -2, 3}, {4, 0, 5}, "Roof") == 0);
    CHECK(faces.entryOf({4, 2, 3}, {0, 2, 3}, {0, 0, 5}, "Roof") == 1);
    CHECK(faces.entryOf({0, -2, 2.8}, {4, -2, 2.8}, {4, -2, 3}, "Fascia") == 2);
    // A rounded ridge leans a little to the south.
    CHECK(faces.entryOf({0, -0.02, 4.98}, {4, -0.02, 4.98}, {4, 0, 4.99}, "Roof") == 0);
}

TEST_CASE("a texture placement on one threshold moves that threshold alone", "[core][native][partslots][surfaceuv]") {
    Project project = house();
    Opening second = project.plan.floors[0].openings[0];
    second.id = "o4";
    second.wall = "w2";
    project.plan.floors[0].openings.push_back(second);
    SurfaceUv placement;
    placement.slot = "Threshold_o4";
    placement.offsetU = 0.5;
    project.plan.surfaceUvs = {placement};

    BuildPlan plan = openingPlan();
    plan.floors[0].openings[0].threshold = {{1.5, -0.1}, {2.5, -0.1}, {2.5, 0.1}, {1.5, 0.1}};
    OpeningBuild other = plan.floors[0].openings[0];
    other.id = "o4";
    other.threshold = {{5.5, -0.1}, {6.5, -0.1}, {6.5, 0.1}, {5.5, 0.1}};
    plan.floors[0].openings.push_back(other);
    NativeBuildInput input;
    input.plan = &plan;
    input.project = &project;
    NativeBuildContext context;
    context.input = &input;
    NativeWorkObject thresholds;
    thresholds.object = "f1_Thresholds";
    thresholds.kind = "thresholds";
    thresholds.id = "f1";
    thresholds.floor = "f1";
    nativekit::Soup soup;
    soup.quad({1.5, -0.1, 0}, {2.5, -0.1, 0}, {2.5, 0.1, 0}, {1.5, 0.1, 0}, "Threshold");
    soup.quad({5.5, -0.1, 0}, {6.5, -0.1, 0}, {6.5, 0.1, 0}, {5.5, 0.1, 0}, "Threshold");
    thresholds.mesh = soup.take("f1_Thresholds");
    context.objects = {thresholds};
    requireOk(runStep("uvs", context));
    // The neutral look repeats each metre, so a UV is its place in metres.
    const NativeMesh& mesh = context.objects[0].mesh;
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        const float x = mesh.positions[i].x;
        CHECK(mesh.uvs[0][i].x == Approx(x > 4.0f ? x - 0.5f : x));
    }
}

TEST_CASE("equal windows get slots of their own in a plain export and stay one shared mesh for an engine", "[core][native][partslots]") {
    const Project built = house();
    NativeScene shared = twoFrames();
    NativePartSlotOptions link;
    link.ownMeshes = false;
    CHECK(namePartSlots(shared, built, link).used.empty());
    CHECK(shared == twoFrames());

    NativeScene scene = twoFrames();
    const NativePartSlotsMade made = namePartSlots(scene, built, {});
    CHECK(namesOf(made.used) == std::set<std::string>{"Frame_o2", "Frame_o3"});
    REQUIRE(scene.meshes.size() == 2);
    CHECK(scene.meshes[scene.instances[0].mesh].submeshes[0].slot == "Frame_o2");
    CHECK(scene.meshes[scene.instances[1].mesh].submeshes[0].slot == "Frame_o3");
    CHECK(scene.meshes[scene.instances[1].mesh].name == "House_f1_o3_Window");
    CHECK(scene.partSlots.at("Frame_o3") == "Frame");
    const SceneMaterials shown(scene);
    CHECK(shown.ofMesh(scene.instances[1].mesh, 0) == 0);

    // The parts of a floor joined for a send keep the slots.
    nativejoin::joinPartsByFloor(scene);
    REQUIRE(scene.instances.size() == 1);
    CHECK(meshSlotNames(scene.meshes[scene.instances[0].mesh]) == std::vector<std::string>{"Frame_o2", "Frame_o3"});
}

TEST_CASE("a shared mesh named after a later object is split without giving a name twice", "[core][native][partslots]") {
    NativeScene scene = twoFrames();
    REQUIRE(scene.meshes.size() == 1);
    scene.meshes[0].name = "House_" + scene.instances[1].object;
    namePartSlots(scene, house(), {});
    REQUIRE(scene.meshes.size() == 2);
    CHECK(scene.meshes[scene.instances[0].mesh].name == "House_" + scene.instances[0].object);
    CHECK(scene.meshes[scene.instances[1].mesh].name == "House_" + scene.instances[1].object);
}

TEST_CASE("a mesh another place still needs as it is gives the split copy a free name", "[core][native][partslots]") {
    NativeScene scene = twoFrames();
    scene.materials.push_back(plainMaterial("asset:oak_leaf:Wood", "OakLeaf_Wood"));
    scene.instances[1].materials = {"asset:oak_leaf:Wood"};
    namePartSlots(scene, house(), {});
    std::set<std::string> names;
    for (const NativeMesh& mesh : scene.meshes) CHECK(names.insert(mesh.name).second);
}

TEST_CASE("a piece that shows an asset's material keeps the asset's slots", "[core][native][partslots]") {
    NativeScene scene = twoFrames();
    scene.materials.push_back(plainMaterial("asset:oak_leaf:Wood", "OakLeaf_Wood"));
    NativeMesh leaf = boxMesh({0, 0, 0}, {0.9, 0.05, 2}, "OakLeaf_Wood");
    setMeshHash(leaf);
    NativeInstance instance;
    instance.mesh = addSceneMesh(scene, leaf);
    instance.object = "f1_o1_Leaf";
    instance.kind = "door";
    instance.id = "o1";
    instance.floor = "f1";
    instance.group = "openings";
    instance.materials = {"asset:oak_leaf:Wood"};
    scene.instances.push_back(instance);
    const NativePartSlotsMade made = namePartSlots(scene, house(), {});
    CHECK(namesOf(made.used) == std::set<std::string>{"Frame_o2", "Frame_o3"});
    CHECK(scene.instances[2].materials == std::vector<std::string>{"asset:oak_leaf:Wood"});
}

TEST_CASE("an export gives every wall side and part of a real building a slot of its own", "[core][native][partslots][export]") {
    TempDir dir("partslots-real");
    const fs::path folder = dir.path() / "Project";
    fs::create_directories(folder);
    BuildRequest build;
    build.projectFolder = folder;
    build.project = house();
    requireOk(runBuild(build).status);

    // The build notes its slots, so a texture can be placed on a frame without any older file.
    const std::optional<BuiltSlots> noted = readBuiltSlots(folder);
    REQUIRE(noted.has_value());
    CHECK(schemaProblemForText("part-slots.schema.json", readTextFile(folder / "build" / "part-slots.json")) == "");
    CHECK(std::any_of(noted->objects.begin(), noted->objects.end(), [](const BuiltObjectSlots& o) { return o.object == "f1_Walls"; }));
    const std::vector<PartSlot> placeable = buildPartSlots(build.project.plan, folder);
    CHECK(std::any_of(placeable.begin(), placeable.end(), [](const PartSlot& s) { return s.name == "Frame_o1"; }));

    ExportRequest request;
    request.projectFolder = folder;
    request.project = build.project;
    request.settings.force = true;
    request.lods = false;
    request.settings.shaping.removeHiddenFaces = false;
    const ExportReport report = runExport(request);
    requireOk(report.status);
    const std::set<std::string> names = namesOf(report.partSlots);
    for (const char* name : {"Wall_w1_Left", "Wall_w1_Right", "Wall_w2_Left", "Wall_w2_Right", "Wall_w3_Left", "Wall_w3_Right", "Wall_w4_Left",
                             "Wall_w4_Right", "WallTop_f1", "Floor_r1", "Ceiling_r1", "Threshold_o1", "Frame_o1", "Door_o1", "Handle_o1", "Frame_o2",
                             "Frame_o3", "Glass_o2", "Glass_o3"}) {
        INFO(name);
        CHECK(names.count(name) == 1);
    }
    for (const UsedPartSlot& slot : report.partSlots) {
        CHECK_FALSE(slot.base.empty());
        CHECK_FALSE(slot.label.empty());
        CHECK_FALSE(slot.object.empty());
    }

    // The file has a material for each of them, and the shared ones nothing shows any more are gone.
    std::set<std::string> materials;
    long long triangles = 0;
    for (const fs::path& file : report.files) {
        const GlbRead read = readGlb(file);
        requireOk(read.status);
        for (const NativeMaterial& m : read.scene.materials) materials.insert(m.key);
        triangles += sceneTriangles(read.scene);
    }
    CHECK(materials.count("Wall_w1_Left") == 1);
    CHECK(materials.count("Glass_o3") == 1);
    CHECK(materials.count("Glass") == 0);
    CHECK(triangles == report.triangles);

    const std::string text = readTextFile(report.materialsFile);
    CHECK(schemaProblemForText("export-materials.schema.json", text) == "");
    bool listed = false;
    const nlohmann::json written = nlohmann::json::parse(text);
    for (const nlohmann::json& slot : written.at("slots")) {
        if (slot.at("slot") != "Glass_o3") continue;
        listed = true;
        CHECK(slot.at("material") == "Glass");
        CHECK(slot.at("base") == "Glass");
    }
    CHECK(listed);
}

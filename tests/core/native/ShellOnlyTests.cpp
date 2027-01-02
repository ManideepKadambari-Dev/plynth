#include "NativeTestScene.h"
#include "StepTestSupport.h"
#include "../SchemaSupport.h"

#include "native/steps/FarBake.h"
#include "native/steps/MeshCut.h"
#include "native/steps/ShellOnly.h"
#include "native/steps/Zones.h"

#include <plynth/core/Build.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/Export.h>
#include <plynth/core/Project.h>
#include <plynth/core/ProjectFiles.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;
using Catch::Approx;

namespace {

void addMaterial(NativeScene& scene, const std::string& slot)
{
    NativeMaterial m = plainMaterial(slot, slot);
    m.hash = std::string(39, 'a') + static_cast<char>('a' + scene.materials.size());
    if (slot == "Glass") m.alpha = NativeAlpha::Blend;
    scene.materials.push_back(m);
}

// Adds a closed box to the scene as an object of a kind.
void addBox(NativeScene& scene, Vec3 lo, Vec3 hi, const std::string& slot, const std::string& kind, const Id& id)
{
    NativeMesh mesh = boxMesh(lo, hi, slot);
    mesh.name = "SM_Sample_f1_" + id;
    mesh.uvs.assign(1, {});
    for (const Float3& p : mesh.positions) mesh.uvs[0].push_back(Float2{p.x + p.z, p.y + p.z});
    setMeshHash(mesh);
    NativeInstance inst;
    inst.mesh = addSceneMesh(scene, std::move(mesh));
    inst.object = "f1_" + id;
    inst.kind = kind;
    inst.id = id;
    inst.floor = "f1";
    inst.group = kind == "item" ? "props" : kind == "window" || kind == "door" ? "openings" : "shell";
    scene.instances.push_back(inst);
}

void addLight(NativeScene& scene, const std::string& name, const std::string& room)
{
    AssemblyComponent lamp;
    lamp.name = name;
    lamp.kind = AssemblyComponentKind::Light;
    lamp.light = AssemblyLightKind::Point;
    lamp.group = "props";
    lamp.intensityLm = 800.0;
    lamp.tags = {"Plynth.Light", room};
    scene.others.push_back(lamp);
}

// A closed room 4 m wide, 3 m deep and 2.7 m high with a window in its front wall, an inside wall with a door, a sofa, a
// lamp inside and one outside.
NativeScene house()
{
    NativeScene scene;
    scene.building = "Sample";
    for (const char* slot : {"Floor", "Roof", "Wall", "Glass", "Inner", "Door", "Sofa"}) addMaterial(scene, slot);
    addBox(scene, {0, 0, -0.2}, {4, 3, 0}, "Floor", "floor", "r1");
    addBox(scene, {-0.2, -0.2, 2.7}, {4.2, 3.2, 2.9}, "Roof", "roof", "roof");
    addBox(scene, {-0.2, 3, -0.2}, {4.2, 3.2, 2.7}, "Wall", "walls", "back");
    addBox(scene, {-0.2, 0, -0.2}, {0, 3, 2.7}, "Wall", "walls", "left");
    addBox(scene, {4, 0, -0.2}, {4.2, 3, 2.7}, "Wall", "walls", "right");
    addBox(scene, {-0.2, -0.2, -0.2}, {1.5, 0, 2.7}, "Wall", "walls", "front1");
    addBox(scene, {2.5, -0.2, -0.2}, {4.2, 0, 2.7}, "Wall", "walls", "front2");
    addBox(scene, {1.5, -0.2, -0.2}, {2.5, 0, 1}, "Wall", "walls", "front3");
    addBox(scene, {1.5, -0.2, 2}, {2.5, 0, 2.7}, "Wall", "walls", "front4");
    addBox(scene, {1.5, -0.12, 1}, {2.5, -0.08, 2}, "Glass", "window", "o1");
    addBox(scene, {2, 1, 0}, {2.1, 3, 2.7}, "Inner", "walls", "inner");
    addBox(scene, {2, 0, 0}, {2.1, 0.9, 2}, "Door", "door", "o2");
    addBox(scene, {0.5, 1.5, 0}, {1.5, 2.5, 0.8}, "Sofa", "item", "i1");
    addLight(scene, "Light_l1", "Room:r1");
    addLight(scene, "Light_l2", "Room:Outside");
    scene.glow = {AssemblyGlow{"Light_l1", "Sofa", 100.0}};
    scene.floors = {NativeFloor{"f1", "Ground", 0.0, 2.7}};
    scene.tags = {"Plynth.Building"};
    return scene;
}

const NativeInstance* named(const NativeScene& scene, const std::string& object)
{
    for (const NativeInstance& inst : scene.instances) {
        if (inst.object == object) return &inst;
    }
    return nullptr;
}

// Whether a mesh has a face that looks a way, with the whole face at a place along an axis.
bool facesAt(const NativeMesh& mesh, int axis, float place)
{
    for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        bool all = true;
        for (std::size_t k = 0; k < 3; ++k) {
            const Float3& p = mesh.positions[mesh.indices[t + k]];
            const float v[3] = {p.x, p.y, p.z};
            all = all && std::abs(v[axis] - place) < 1e-4f;
        }
        if (all) return true;
    }
    return false;
}

// The house with a curtain wall for its front: two panes in a frame, as one object. withGlass off leaves the panes out.
NativeScene glassHouse(bool withGlass = true)
{
    NativeScene scene = house();
    scene.instances.erase(scene.instances.begin() + 5, scene.instances.begin() + 10);
    nativecut::MeshJoin join;
    join.add(boxMesh({0, -0.1, -0.2}, {4, 0, 0.05}, "Wall"), kNativeIdentity);
    join.add(boxMesh({0, -0.1, 2.6}, {4, 0, 2.7}, "Wall"), kNativeIdentity);
    join.add(boxMesh({0, -0.1, 0.05}, {0.05, 0, 2.6}, "Wall"), kNativeIdentity);
    join.add(boxMesh({1.95, -0.1, 0.05}, {2.05, 0, 2.6}, "Wall"), kNativeIdentity);
    join.add(boxMesh({3.95, -0.1, 0.05}, {4, 0, 2.6}, "Wall"), kNativeIdentity);
    if (withGlass) {
        join.add(boxMesh({0.05, -0.06, 0.05}, {1.95, -0.048, 2.6}, "Glass"), kNativeIdentity);
        join.add(boxMesh({2.05, -0.06, 0.05}, {3.95, -0.048, 2.6}, "Glass"), kNativeIdentity);
    }
    NativeInstance inst;
    inst.mesh = addSceneMesh(scene, join.finish("SM_Sample_f1_cw_Curtain"));
    inst.object = "f1_cw_Curtain";
    inst.kind = "curtain_wall";
    inst.id = "cw";
    inst.floor = "f1";
    inst.group = "props";
    scene.instances.push_back(inst);
    return scene;
}

// A project folder whose native build is the house.
struct ShellExport {
    explicit ShellExport(const std::string& tag) : dir(tag)
    {
        project = makeNewProject();
        project.settings.name = "Sample";
        fs::create_directories(buildFolder(dir.path()));
        requireOk(writeGlb(house(), buildFolder(dir.path()) / std::string(kBuildGlbFileName)));
    }

    ExportRequest request(ExportProfile profile, bool shellOnly) const
    {
        ExportRequest r;
        r.projectFolder = dir.path();
        r.project = project;
        r.settings.force = true;
        r.settings.profile = profile;
        r.settings.shaping.shellOnly = shellOnly;
        r.settings.shaping.fakeInteriorsCell = 32;
        if (profile == ExportProfile::Unreal) r.outputFolder = buildFolder(dir.path()) / "links" / "unreal" / "out";
        return r;
    }

    TempDir dir;
    Project project;
};

nlohmann::json jsonOf(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return nlohmann::json::parse(in);
}

}

TEST_CASE("a shell keeps only what can be seen from outside", "[core][native][shellonly]") {
    NativeScene scene = house();
    const long long before = sceneTriangles(scene);
    const nativeshell::ShellMade made = nativeshell::keepShell(scene, true, std::nullopt);

    // No furniture, no inside wall, no inside door and no floor, as none of them shows.
    for (const char* gone : {"f1_i1", "f1_inner", "f1_o2", "f1_r1"}) {
        INFO(gone);
        CHECK(named(scene, gone) == nullptr);
    }
    // The back wall keeps its outside and loses the side to the room.
    const NativeInstance* back = named(scene, "f1_back");
    REQUIRE(back != nullptr);
    CHECK(facesAt(scene.meshes[back->mesh], 1, 3.2f));
    CHECK_FALSE(facesAt(scene.meshes[back->mesh], 1, 3.0f));
    const NativeInstance* roof = named(scene, "f1_roof");
    REQUIRE(roof != nullptr);
    CHECK(facesAt(scene.meshes[roof->mesh], 2, 2.9f));
    CHECK_FALSE(facesAt(scene.meshes[roof->mesh], 2, 2.7f));
    // The sides of the window hole stay, also behind the glass, where a corner of them may show.
    CHECK(facesAt(scene.meshes[named(scene, "f1_front1")->mesh], 0, 1.5f));
    REQUIRE(named(scene, "f1_o1") != nullptr);

    CHECK(made.backPlanes == 1);
    CHECK(made.triangles == sceneTriangles(scene));
    CHECK(made.leftOut == before - (made.triangles - 2));
    const NativeInstance* planes = named(scene, "Sample_f1_Window_Backs");
    REQUIRE(planes != nullptr);
    const NativeMesh& plane = scene.meshes[planes->mesh];
    CHECK(plane.submeshes.size() == 1);
    CHECK(plane.submeshes[0].slot == nativezone::kBackSlot);
    CHECK(plane.collision == AssemblyCollision::None);
    for (const Float3& p : plane.positions) CHECK(p.y == Approx(-0.10f).margin(1e-4));
    CHECK(plane.normals[0].y == Approx(-1.0f));

    // Only the outside lamp stays, and only the materials that still show.
    REQUIRE(scene.others.size() == 1);
    CHECK(scene.others[0].name == "Light_l2");
    CHECK(scene.glow.empty());
    std::vector<std::string> slots;
    for (const NativeMaterial& m : scene.materials) slots.push_back(m.slot);
    std::sort(slots.begin(), slots.end());
    CHECK(slots == std::vector<std::string>{"Glass", "Roof", "Wall", "Window_Back"});
}

TEST_CASE("a mesh placed inside and outside stays shared and whole where one place shows it", "[core][native][shellonly]") {
    NativeScene scene = house();
    NativeInstance again = scene.instances[9]; // the window, once more on the back wall's outside
    again.object = "f1_o3";
    again.id = "o3";
    again.transform[13] = 3.4;
    scene.instances.push_back(again);
    nativeshell::keepShell(scene, true, std::nullopt);
    REQUIRE(named(scene, "f1_o1") != nullptr);
    REQUIRE(named(scene, "f1_o3") != nullptr);
    CHECK(named(scene, "f1_o1")->mesh == named(scene, "f1_o3")->mesh);
}

TEST_CASE("a library asset is kept whole or dropped whole", "[core][native][shellonly]") {
    NativeScene scene = house();
    scene.instances[9].library = NativeLibrarySource{"window", "", ""};
    scene.instances[11].library = NativeLibrarySource{"door", "", ""};
    const long long pane = meshTriangles(scene.meshes[scene.instances[9].mesh]);
    nativeshell::keepShell(scene, true, std::nullopt);
    REQUIRE(named(scene, "f1_o1") != nullptr);
    CHECK(meshTriangles(scene.meshes[named(scene, "f1_o1")->mesh]) == pane);
    CHECK(named(scene, "f1_o2") == nullptr);
}

TEST_CASE("a window round a corner gets a back plane for each side", "[core][native][shellonly]") {
    using nativeshell::OutsideFace;
    const std::vector<OutsideFace> faces{
        OutsideFace{{{0, 0, 0}, {2, 0, 0}, {2, 0, 1}}}, OutsideFace{{{0, 0, 0}, {2, 0, 1}, {0, 0, 1}}}, // looks along -y
        OutsideFace{{{2, 0, 0}, {2, 2, 0}, {2, 2, 1}}}, OutsideFace{{{2, 0, 0}, {2, 2, 1}, {2, 0, 1}}}, // looks along +x
        OutsideFace{{{0, 0, 1}, {0.05, 0, 1}, {0.05, 0.05, 1}}}};                                      // a sliver looking up
    const std::vector<nativeshell::Backing> planes = nativeshell::backingsOf(faces);
    REQUIRE(planes.size() == 2);
    for (const nativeshell::Backing& plane : planes) {
        CHECK(plane.right - plane.left == Approx(2.0));
        CHECK(plane.top - plane.bottom == Approx(1.0));
        CHECK(plane.normal[2] == Approx(0.0).margin(1e-9));
    }
    CHECK(nativeshell::backingsOf({}).empty());
}

TEST_CASE("a face in a courtyard or under a balcony is seen from some way", "[core][native][shellonly]") {
    // A face that looks down at a slab two metres below, open at its sides.
    NativeMesh slab = boxMesh({-2, -2, -0.2}, {2, 2, 0}, "Slab");
    const nativefar::OpenView view(std::vector<nativefar::OpenView::Place>{nativefar::OpenView::Place{&slab, kNativeIdentity}}, {}, {});
    const std::array<Float3, 3> under{Float3{-0.5f, -0.5f, 2.0f}, Float3{-0.5f, 0.5f, 2.0f}, Float3{0.5f, -0.5f, 2.0f}};
    CHECK_FALSE(view.sees(under));
    CHECK(view.seesFromAnywhere(under));
    // Inside the slab nothing gets out.
    const std::array<Float3, 3> buried{Float3{-0.5f, -0.5f, -0.1f}, Float3{-0.5f, 0.5f, -0.1f}, Float3{0.5f, -0.5f, -0.1f}};
    CHECK_FALSE(view.seesFromAnywhere(buried));
}

TEST_CASE("nothing behind a curtain wall stays in a shell", "[core][native][shellonly]") {
    for (const bool link : {false, true}) {
        INFO(link);
        NativeScene scene = glassHouse();
        // The detailed door of a library stands in the inside wall.
        for (NativeInstance& inst : scene.instances) {
            if (inst.object == "f1_o2") inst.library = NativeLibrarySource{"door", "", ""};
        }
        const nativeshell::ShellMade made = nativeshell::keepShell(scene, link, std::nullopt);
        for (const char* gone : {"f1_i1", "f1_inner", "f1_o2", "f1_r1"}) {
            INFO(gone);
            CHECK(named(scene, gone) == nullptr);
        }
        CHECK_FALSE(facesAt(scene.meshes[named(scene, "f1_back")->mesh], 1, 3.0f));
        // The glass keeps the side that looks out.
        const NativeInstance* curtain = named(scene, "f1_cw_Curtain");
        REQUIRE(curtain != nullptr);
        CHECK(facesAt(scene.meshes[curtain->mesh], 1, -0.06f));
        CHECK_FALSE(facesAt(scene.meshes[curtain->mesh], 1, -0.048f));

        // A link shows the rooms in the glass itself. A plain file gets one plane for both panes.
        CHECK(made.backPlanes == (link ? 0 : 1));
        const NativeInstance* planes = named(scene, "Sample_f1_Window_Backs");
        REQUIRE((planes != nullptr) == !link);
        if (!planes) continue;
        const NativeMesh& plane = scene.meshes[planes->mesh];
        CHECK(meshTriangles(plane) == 2);
        CHECK(plane.boundsMin.x == Approx(0.05f).margin(1e-4));
        CHECK(plane.boundsMax.x == Approx(3.95f).margin(1e-4));
        for (const Float3& p : plane.positions) CHECK(p.y == Approx(-0.04f).margin(1e-4));
        CHECK(plane.normals[0].y == Approx(-1.0f));
    }
}

TEST_CASE("an inside door does not show through the gaps of an outside door", "[core][native][shellonly]") {
    // With leaves the front has a glazed double door, without them an open passage.
    for (const bool withLeaves : {true, false}) {
        INFO(withLeaves);
        NativeScene scene = house();
        scene.instances.erase(scene.instances.begin() + 5, scene.instances.begin() + 12);
        addBox(scene, {-0.2, -0.2, -0.2}, {1, 0, 2.7}, "Wall", "walls", "front1");
        addBox(scene, {3, -0.2, -0.2}, {4.2, 0, 2.7}, "Wall", "walls", "front2");
        addBox(scene, {1, -0.2, 2.1}, {3, 0, 2.7}, "Wall", "walls", "front3");
        addBox(scene, {1, -0.2, -0.2}, {3, 0, 0}, "Wall", "walls", "front4");
        // Two leaves with 1 cm round each and between them.
        for (const double x : {1.01, 2.01}) {
            if (!withLeaves) break;
            const double end = x + 0.98;
            addBox(scene, {x, -0.12, 0.01}, {x + 0.1, -0.08, 2.09}, "Door", "door", "o1");
            addBox(scene, {end - 0.1, -0.12, 0.01}, {end, -0.08, 2.09}, "Door", "door", "o1");
            addBox(scene, {x + 0.1, -0.12, 0.01}, {end - 0.1, -0.08, 0.2}, "Door", "door", "o1");
            addBox(scene, {x + 0.1, -0.12, 1.99}, {end - 0.1, -0.08, 2.09}, "Door", "door", "o1");
            addBox(scene, {x + 0.1, -0.105, 0.2}, {end - 0.1, -0.095, 1.99}, "Glass", "door", "o1");
        }
        // The inside door stands so that a ray straight out of it passes between the two leaves.
        addBox(scene, {0, 1.5, 0}, {1.6467, 1.6, 2.7}, "Inner", "walls", "inner1");
        addBox(scene, {2.6467, 1.5, 0}, {4, 1.6, 2.7}, "Inner", "walls", "inner2");
        addBox(scene, {1.6467, 1.5, 2}, {2.6467, 1.6, 2.7}, "Inner", "walls", "inner3");
        addBox(scene, {1.6467, 1.5, 0}, {2.6467, 1.6, 2}, "Door", "door", "o2");
        scene.instances.back().library = NativeLibrarySource{"door", "", ""};
        const nativeshell::ShellMade made = nativeshell::keepShell(scene, true, std::nullopt);
        if (!withLeaves) {
            CHECK(named(scene, "f1_o2") != nullptr);
            continue;
        }
        for (const char* gone : {"f1_o2", "f1_inner1", "f1_inner2", "f1_inner3", "f1_r1"}) {
            INFO(gone);
            CHECK(named(scene, gone) == nullptr);
        }
        CHECK(std::count_if(scene.instances.begin(), scene.instances.end(), [](const NativeInstance& i) { return i.id == "o1"; }) == 10);
        CHECK(facesAt(scene.meshes[named(scene, "f1_o1")->mesh], 1, -0.12f));
        CHECK(made.backPlanes == 1);
        CHECK(named(scene, "Sample_f1_Window_Backs") != nullptr);
    }
}

TEST_CASE("nothing inside shows through the floor of a doorway", "[core][native][shellonly]") {
    BuildPlan plan;
    FloorBuild floor;
    floor.id = "f1";
    for (const double x : {0.0, 2.1}) {
        RoomBuild room;
        room.id = x == 0.0 ? "r1" : "r2";
        room.polygons = {WorldPolygon{{{x, 0}, {x == 0.0 ? 2.0 : 4.0, 0}, {x == 0.0 ? 2.0 : 4.0, 3}, {x, 3}}, {}}};
        floor.rooms.push_back(room);
    }
    OpeningBuild doorway;
    doorway.id = "o2";
    doorway.threshold = {{2, 0}, {2.1, 0}, {2.1, 1}, {2, 1}};
    floor.openings = {doorway};
    WallSolid wall;
    wall.height = 2.7;
    wall.outline.points = {{2, 1}, {2.1, 1}, {2.1, 3}, {2, 3}};
    floor.wallSolids = {wall};
    plan.floors = {floor};
    for (const bool withPlan : {false, true}) {
        INFO(withPlan);
        NativeScene scene = house();
        for (NativeInstance& inst : scene.instances) {
            if (inst.object == "f1_o2") inst.library = NativeLibrarySource{"door", "", ""};
        }
        // The floor faces of the two rooms end at the inside wall, and the ground under the door is open.
        scene.instances.erase(scene.instances.begin());
        addBox(scene, {0, 0, -0.2}, {2, 3, 0}, "Floor", "floor", "r1");
        addBox(scene, {2.1, 0, -0.2}, {4, 3, 0}, "Floor", "floor", "r2");
        const nativeshell::ShellMade made = nativeshell::keepShell(scene, true, std::nullopt, withPlan ? &plan : nullptr);
        CHECK((named(scene, "f1_o2") == nullptr) == withPlan);
        if (!withPlan) continue;
        CHECK(named(scene, "f1_inner") == nullptr);
        CHECK(named(scene, "f1_o1") != nullptr);
        CHECK(made.backPlanes == 1);
    }
}

TEST_CASE("a balcony over open ground keeps its underside", "[core][native][shellonly]") {
    BuildPlan plan;
    FloorBuild floor;
    floor.id = "f1";
    floor.slab.bottom = 1.2;
    floor.slab.top = 1.4;
    floor.slab.polygons = {WorldPolygon{{{0, 3.2}, {4, 3.2}, {4, 4.7}, {0, 4.7}}, {}}};
    plan.floors = {floor};
    NativeScene scene = house();
    addBox(scene, {0, 3.2, 1.2}, {4, 4.7, 1.4}, "Roof", "slab", "balcony");
    nativeshell::keepShell(scene, true, std::nullopt, &plan);
    const NativeInstance* balcony = named(scene, "f1_balcony");
    REQUIRE(balcony != nullptr);
    CHECK(facesAt(scene.meshes[balcony->mesh], 2, 1.2f));
    CHECK(facesAt(scene.meshes[balcony->mesh], 2, 1.4f));
    CHECK(facesAt(scene.meshes[balcony->mesh], 1, 4.7f));
}

TEST_CASE("an all glass library panel gets a back plane in a link too", "[core][native][shellonly]") {
    NativeScene scene = glassHouse(false);
    addBox(scene, {0.05, -0.06, 0.05}, {1.95, -0.048, 2.6}, "Glass", "curtain_wall", "cw");
    addBox(scene, {2.05, -0.06, 0.05}, {3.95, -0.048, 2.6}, "Glass", "curtain_wall", "cw");
    for (NativeInstance& inst : scene.instances) {
        if (inst.object == "f1_cw") inst.library = NativeLibrarySource{"panel", "", ""};
    }
    const nativeshell::ShellMade made = nativeshell::keepShell(scene, true, std::nullopt);
    CHECK(made.backPlanes == 1);
    CHECK(named(scene, "f1_cw") != nullptr);
    CHECK(named(scene, "f1_o2") == nullptr);
    CHECK(named(scene, "f1_inner") == nullptr);
}

TEST_CASE("a glass roof over a room closes it", "[core][native][shellonly]") {
    NativeScene scene = house();
    scene.instances.erase(scene.instances.begin() + 1);
    addBox(scene, {-0.2, -0.2, 2.7}, {4.2, 3.2, 2.72}, "Glass", "roof", "glassroof");
    const nativeshell::ShellMade made = nativeshell::keepShell(scene, false, std::nullopt);
    for (const char* gone : {"f1_i1", "f1_inner", "f1_o2", "f1_r1"}) {
        INFO(gone);
        CHECK(named(scene, gone) == nullptr);
    }
    // One for the window and two for the roof, which is wider than one picture.
    CHECK(made.backPlanes == 3);
}

TEST_CASE("glass without an inside behind it stays clear and hides nothing", "[core][native][shellonly]") {
    struct Pane {
        const char* kind;
        Vec3 lo;
        Vec3 hi;
    };
    NativeScene bare = house();
    const nativeshell::ShellMade without = nativeshell::keepShell(bare, false, std::nullopt);
    for (const Pane& pane : {Pane{"railing", {0, -1.5, 0}, {4, -1.488, 1.1}},       // round a terrace
                             Pane{"railing", {1.4, -0.36, 1}, {2.6, -0.348, 2}},    // close in front of the window
                             Pane{"canopy", {0, -1.5, 2.5}, {4, -0.25, 2.512}},      // over the front
                             Pane{"site", {-2, -3, 0}, {6, -2.988, 2}}}) {          // a screen in the garden
        INFO(pane.kind << " at " << pane.lo.y);
        NativeScene scene = house();
        addBox(scene, pane.lo, pane.hi, "Glass", pane.kind, "pane");
        const nativeshell::ShellMade made = nativeshell::keepShell(scene, false, std::nullopt);
        const NativeInstance* glass = named(scene, "f1_pane");
        REQUIRE(glass != nullptr);
        CHECK(facesAt(scene.meshes[glass->mesh], 1, static_cast<float>(pane.lo.y)));
        CHECK(facesAt(scene.meshes[glass->mesh], 1, static_cast<float>(pane.hi.y)));
        CHECK(made.backPlanes == without.backPlanes);
        CHECK(made.triangles - meshTriangles(scene.meshes[glass->mesh]) == without.triangles);
    }
}

TEST_CASE("a shell only export writes the outside with the rooms in its windows and reports it", "[core][native][export][shellonly]") {
    for (const ExportProfile profile : {ExportProfile::Plain, ExportProfile::Unreal}) {
        INFO(static_cast<int>(profile));
        ShellExport f("shell-only-export");
        // What a send of the whole building left, which an engine would still read.
        const fs::path leftover = f.request(profile, true).outputFolder / "Sample_openings.json";
        const fs::path renamed = f.request(profile, true).outputFolder / "Older_library.json";
        if (profile == ExportProfile::Unreal) {
            fs::create_directories(leftover.parent_path());
            std::ofstream(leftover) << "{}";
            std::ofstream(renamed) << "{}";
        }
        const ExportReport report = runExport(f.request(profile, true));
        requireOk(report.status);
        REQUIRE(report.exported);
        if (profile == ExportProfile::Unreal) CHECK_FALSE(fs::exists(leftover));
        CHECK_FALSE(fs::exists(renamed));
        REQUIRE(report.shellOnly.has_value());
        CHECK(report.shellOnly->backPlanes == 1);
        CHECK(report.shellOnly->triangles > 0);
        CHECK(report.shellOnly->meshes > 0);
        CHECK(report.shellOnly->textures >= 1);
        CHECK(report.shellOnly->leftOutTriangles > 0);
        CHECK_FALSE(report.gameplay.enabled);
        // The pictures of the rooms come without asking, and were made while the furniture was still there.
        REQUIRE(report.interiors.has_value());
        CHECK(report.interiors->rooms == 1);

        const nlohmann::json written = jsonOf(report.reportFile);
        INFO(schemaProblem("export-report.schema.json", written));
        CHECK(schemaProblem("export-report.schema.json", written).empty());
        const fs::path out = profile == ExportProfile::Unreal ? f.request(profile, true).outputFolder : f.dir.path() / "export";
        const ExportReportRead read = readExportReportIn(out);
        requireOk(read.status);
        CHECK(read.report.shellOnly == report.shellOnly);

        // The choice off gives the whole building again.
        const ExportReport whole = runExport(f.request(profile, false));
        requireOk(whole.status);
        CHECK_FALSE(whole.shellOnly.has_value());
        CHECK(whole.triangles > report.triangles);
    }
}

TEST_CASE("the windows of a plain shell glow with the picture of a room", "[core][native][export][shellonly]") {
    ShellExport f("shell-only-glow");
    const ExportReport report = runExport(f.request(ExportProfile::Plain, true));
    requireOk(report.status);
    REQUIRE(report.files.size() == 1);
    GlbReadOptions options;
    options.imageFolder = f.dir.path() / "images";
    const GlbRead read = readGlb(report.files[0], options);
    requireOk(read.status);
    const auto back = std::find_if(read.scene.materials.begin(), read.scene.materials.end(), [](const NativeMaterial& m) { return m.slot == nativezone::kBackSlot; });
    REQUIRE(back != read.scene.materials.end());
    CHECK(std::any_of(back->textures.begin(), back->textures.end(), [](const LibraryTexture& t) { return t.role == "emission"; }));
    CHECK(back->emission[0] == Approx(1.0f));
}

TEST_CASE("the saved shell choice reaches a plain export", "[core][native][export][shellonly]") {
    ShellExport f("shell-only-saved");
    ExportOptions options;
    options.shared.shellOnly = true;
    options.shared.splitInterior = true;
    options.shared.exteriorVersion = true;
    requireOk(writeExportOptions(f.dir.path(), options));
    const ExportReport report = runExport(f.request(ExportProfile::Plain, false));
    requireOk(report.status);
    CHECK(report.shellOnly.has_value());
    // Nothing to split and no second outside version.
    CHECK_FALSE(report.interiorSplit.has_value());
    CHECK(report.exteriorFile.empty());
}

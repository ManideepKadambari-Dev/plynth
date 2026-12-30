#include "NativeTestScene.h"
#include "../SchemaSupport.h"

#include "native/steps/HiddenFaces.h"
#include "native/steps/MeshCut.h"
#include "native/steps/Zones.h"

#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/Project.h>
#include <plynth/core/native/NativeExport.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <set>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;
using Catch::Approx;

namespace {

struct P {
    float x, y, z;
};

// A flat face of four corners in a slot. The corners are put in the order that makes the face look the way facing says.
void face(nativecut::MeshJoin& join, const std::string& slot, P facing, P a, P b, P c, P d)
{
    const auto normalOf = [](P p, P q, P r) {
        const float ux = q.x - p.x, uy = q.y - p.y, uz = q.z - p.z;
        const float vx = r.x - p.x, vy = r.y - p.y, vz = r.z - p.z;
        return P{uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx};
    };
    P n = normalOf(a, b, c);
    if (n.x * facing.x + n.y * facing.y + n.z * facing.z < 0.0f) {
        std::swap(b, d);
        n = normalOf(a, b, c);
    }
    const float length = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
    const Float3 normal{n.x / length, n.y / length, n.z / length};
    const Float3 q[4] = {{a.x, a.y, a.z}, {b.x, b.y, b.z}, {c.x, c.y, c.z}, {d.x, d.y, d.z}};
    const Float2 uv[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    const Float3 t0[3] = {q[0], q[1], q[2]};
    const Float3 t1[3] = {q[0], q[2], q[3]};
    const Float2 u0[3] = {uv[0], uv[1], uv[2]};
    const Float2 u1[3] = {uv[0], uv[2], uv[3]};
    join.addTriangle(slot, t0, normal, u0);
    join.addTriangle(slot, t1, normal, u1);
}

// One side of the front wall, around the window hole, as the cut of a real wall leaves it: 8 faces with no loose edge.
// y is the side of the wall and facing which way it looks.
void frontSide(nativecut::MeshJoin& j, const std::string& slot, float y, P facing)
{
    const float h = 3.0f, L = 4.0f, x0 = 1.5f, x1 = 2.5f, z0 = 1.0f, z1 = 2.0f;
    face(j, slot, facing, {0, y, 0}, {x0, y, 0}, {x0, y, z0}, {0, y, z0});
    face(j, slot, facing, {0, y, z0}, {x0, y, z0}, {x0, y, z1}, {0, y, z1});
    face(j, slot, facing, {0, y, z1}, {x0, y, z1}, {x0, y, h}, {0, y, h});
    face(j, slot, facing, {x1, y, 0}, {L, y, 0}, {L, y, z0}, {x1, y, z0});
    face(j, slot, facing, {x1, y, z0}, {L, y, z0}, {L, y, z1}, {x1, y, z1});
    face(j, slot, facing, {x1, y, z1}, {L, y, z1}, {L, y, h}, {x1, y, h});
    face(j, slot, facing, {x0, y, 0}, {x1, y, 0}, {x1, y, z0}, {x0, y, z0});
    face(j, slot, facing, {x0, y, z1}, {x1, y, z1}, {x1, y, h}, {x0, y, h});
}

// A room of walls 0.2 m thick on a 4 m square, 3 m high with no ceiling or floor, and a window hole 1 m wide in the front wall.
// 11 faces outside, 4 tops, 11 on the room side and 4 faces of the hole: two triangles each.
NativeMesh roomWalls()
{
    nativecut::MeshJoin j;
    const float h = 3.0f, t = 0.2f, L = 4.0f, x0 = 1.5f, x1 = 2.5f, z0 = 1.0f, z1 = 2.0f;
    frontSide(j, "Exterior_Wall", 0.0f, {0, -1, 0});
    face(j, "Exterior_Wall", {-1, 0, 0}, {0, 0, 0}, {0, L, 0}, {0, L, h}, {0, 0, h});
    face(j, "Exterior_Wall", {1, 0, 0}, {L, 0, 0}, {L, L, 0}, {L, L, h}, {L, 0, h});
    face(j, "Exterior_Wall", {0, 1, 0}, {0, L, 0}, {L, L, 0}, {L, L, h}, {0, L, h});
    face(j, "Wall_Top", {0, 0, 1}, {0, 0, h}, {L, 0, h}, {L, t, h}, {0, t, h});
    face(j, "Wall_Top", {0, 0, 1}, {0, L - t, h}, {L, L - t, h}, {L, L, h}, {0, L, h});
    face(j, "Wall_Top", {0, 0, 1}, {0, t, h}, {t, t, h}, {t, L - t, h}, {0, L - t, h});
    face(j, "Wall_Top", {0, 0, 1}, {L - t, t, h}, {L, t, h}, {L, L - t, h}, {L - t, L - t, h});
    frontSide(j, "Wall_Inside", t, {0, 1, 0});
    face(j, "Wall_Inside", {1, 0, 0}, {t, t, 0}, {t, L - t, 0}, {t, L - t, h}, {t, t, h});
    face(j, "Wall_Inside", {-1, 0, 0}, {L - t, t, 0}, {L - t, L - t, 0}, {L - t, L - t, h}, {L - t, t, h});
    face(j, "Wall_Inside", {0, -1, 0}, {t, L - t, 0}, {L - t, L - t, 0}, {L - t, L - t, h}, {t, L - t, h});
    face(j, "Reveal", {1, 0, 0}, {x0, 0, z0}, {x0, t, z0}, {x0, t, z1}, {x0, 0, z1});
    face(j, "Reveal", {-1, 0, 0}, {x1, 0, z0}, {x1, t, z0}, {x1, t, z1}, {x1, 0, z1});
    face(j, "Reveal", {0, 0, 1}, {x0, 0, z0}, {x1, 0, z0}, {x1, t, z0}, {x0, t, z0});
    face(j, "Reveal", {0, 0, -1}, {x0, 0, z1}, {x1, 0, z1}, {x1, t, z1}, {x0, t, z1});
    return j.finish("SM_Room_f1_Walls");
}

// A pane that fills the hole, facing out and in.
NativeMesh windowPane()
{
    nativecut::MeshJoin j;
    face(j, "Glass", {0, -1, 0}, {1.5f, 0.1f, 1.0f}, {2.5f, 0.1f, 1.0f}, {2.5f, 0.1f, 2.0f}, {1.5f, 0.1f, 2.0f});
    face(j, "Glass", {0, 1, 0}, {1.5f, 0.1f, 1.0f}, {2.5f, 0.1f, 1.0f}, {2.5f, 0.1f, 2.0f}, {1.5f, 0.1f, 2.0f});
    return j.finish("SM_Room_o1_Window");
}

// A door leaf standing in the room, seen from both sides.
NativeMesh roomDoor()
{
    nativecut::MeshJoin j;
    face(j, "Door", {1, 0, 0}, {2.0f, 1.0f, 0.0f}, {2.0f, 2.0f, 0.0f}, {2.0f, 2.0f, 2.0f}, {2.0f, 1.0f, 2.0f});
    face(j, "Door", {-1, 0, 0}, {2.0f, 1.0f, 0.0f}, {2.0f, 2.0f, 0.0f}, {2.0f, 2.0f, 2.0f}, {2.0f, 1.0f, 2.0f});
    return j.finish("SM_Room_o2_Door");
}

NativeScene roomScene()
{
    NativeScene scene;
    scene.building = "Room";
    int number = 0;
    for (const char* slot : {"Exterior_Wall", "Wall_Top", "Wall_Inside", "Reveal", "Glass", "Door", "Chair", "wall", "trim"}) {
        NativeMaterial m = plainMaterial(slot, slot);
        m.hash = std::string(40, static_cast<char>('a' + number++));
        if (std::string(slot) == "Glass") m.alpha = NativeAlpha::Blend;
        scene.materials.push_back(std::move(m));
    }
    NativeInstance walls;
    walls.mesh = addSceneMesh(scene, roomWalls());
    walls.object = "f1_Walls";
    walls.kind = "walls";
    walls.floor = "f1";
    walls.group = "shell";
    NativeInstance window;
    window.mesh = addSceneMesh(scene, windowPane());
    window.object = "f1_o1_Window";
    window.kind = "window";
    window.id = "o1";
    window.floor = "f1";
    window.group = "openings";
    NativeInstance door;
    door.mesh = addSceneMesh(scene, roomDoor());
    door.object = "f1_o2_Door";
    door.kind = "door";
    door.id = "o2";
    door.floor = "f1";
    door.group = "openings";
    NativeInstance chair;
    chair.mesh = addSceneMesh(scene, cubeMesh("SM_Chair", 0.5f));
    chair.object = "f1_i1_Chair";
    chair.kind = "item";
    chair.id = "i1";
    chair.floor = "f1";
    chair.group = "props";
    chair.transform[12] = 3.0;
    chair.transform[13] = 3.0;
    scene.instances = {walls, window, door, chair};
    scene.floors = {NativeFloor{"f1", "Ground", 0.0, 3.0}};
    scene.tags = {"Plynth.Building"};
    return scene;
}

struct Fixture {
    explicit Fixture(const std::string& tag) : dir(tag)
    {
        project = makeNewProject();
        project.settings.name = "Room";
        scene = roomScene();
        fs::create_directories(buildFolder(dir.path()));
        requireOk(writeGlb(scene, buildFolder(dir.path()) / std::string(kBuildGlbFileName)));
    }

    ExportRequest request() const
    {
        ExportRequest r;
        r.projectFolder = dir.path();
        r.project = project;
        r.settings.force = true;
        return r;
    }

    TempDir dir;
    Project project;
    NativeScene scene;
};

long long trianglesOf(const NativeScene& scene, const std::string& object)
{
    for (const NativeInstance& inst : scene.instances) {
        if (inst.object == object) return meshTriangles(scene.meshes[inst.mesh]);
    }
    return -1;
}

}

TEST_CASE("faces that cannot be seen from outside are inside, the faces of an opening are outside", "[core][native][zones][nx339]") {
    const NativeScene scene = roomScene();
    const nativezone::Zones zones = nativezone::classifyZones(scene);
    REQUIRE(zones.instances.size() == 4);
    const nativezone::InstanceZone& walls = zones.instances[0];
    // 11 outside faces, 4 tops, 11 room faces, 4 faces of the hole: two triangles each.
    CHECK(walls.insideTriangles == 2 * 11);
    CHECK(walls.outsideTriangles == 2 * (11 + 4 + 4));
    CHECK(walls.mixed());
    CHECK(zones.instances[1].outsideTriangles == 4);   // the window pane is seen from the street
    CHECK(zones.instances[2].allInside());              // a door in the room
    CHECK(zones.instances[3].allInside());              // furniture
    REQUIRE(zones.insideOpenings.size() == 1);
    CHECK(zones.insideOpenings[0] == "o2");
}

TEST_CASE("rooms as separate meshes cut a mixed mesh in two and lose no triangle", "[core][native][zones][export][nx339]") {
    Fixture f("zones-split");
    ExportRequest r = f.request();
    r.settings.shaping.splitInterior = true;
    const ExportReport report = runExport(r);
    requireOk(report.status);
    REQUIRE(report.interiorSplit.has_value());
    CHECK(report.interiorSplit->splitObjects == 1);
    CHECK(report.interiorSplit->insideTriangles == 22 + 4 + 12);
    CHECK(report.interiorSplit->insideOpenings == std::vector<std::string>{"o2"});
    REQUIRE_FALSE(report.files.empty());
    NativeScene all;
    for (const fs::path& file : report.files) {
        const GlbRead read = readGlb(file);
        requireOk(read.status);
        for (const NativeInstance& inst : read.scene.instances) {
            NativeInstance copy = inst;
            copy.mesh = addSceneMesh(all, read.scene.meshes[inst.mesh]);
            all.instances.push_back(copy);
        }
    }
    const long long outside = trianglesOf(all, "f1_Walls");
    const long long inside = trianglesOf(all, "f1_Walls_Inside");
    CHECK(outside == 2 * (11 + 4 + 4));
    CHECK(inside == 22);
    CHECK(outside + inside == meshTriangles(f.scene.meshes[0]));
    CHECK(trianglesOf(all, "f1_o2_Door_Inside") == -1);   // a door in the room is whole
    CHECK(trianglesOf(all, "f1_o2_Door") == 4);
    CHECK(trianglesOf(all, "f1_i1_Chair") == 12);
}

TEST_CASE("without the switch nothing is cut", "[core][native][zones][export][nx339]") {
    Fixture f("zones-off");
    const ExportReport report = runExport(f.request());
    requireOk(report.status);
    CHECK_FALSE(report.interiorSplit.has_value());
    CHECK(report.exteriorFile.empty());
}

TEST_CASE("the project's saved shared choices switch the split on", "[core][native][zones][export][nx339]") {
    Fixture f("zones-shared");
    ExportOptions options;
    options.shared.splitInterior = true;
    requireOk(writeExportOptions(f.dir.path(), options));
    const ExportReport report = runExport(f.request());
    requireOk(report.status);
    REQUIRE(report.interiorSplit.has_value());
    CHECK(report.interiorSplit->splitObjects == 1);
}

TEST_CASE("the outside only version is one mesh of the outside faces with a back plane in each opening", "[core][native][zones][export][nx339]") {
    Fixture f("zones-exterior");
    ExportRequest r = f.request();
    r.settings.shaping.exteriorOnly = true;
    const ExportReport report = runExport(r);
    requireOk(report.status);
    REQUIRE(fs::is_regular_file(report.exteriorFile));
    REQUIRE(fs::is_regular_file(report.exteriorData));
    CHECK(report.exteriorFile.filename() == "Room_Exterior.glb");
    CHECK(report.exteriorBackPlanes == 1);
    // The walls' outside faces and the pane, and two triangles for the plane.
    CHECK(report.exteriorTriangles == 2 * (11 + 4 + 4) + 4 + 2);
    const GlbRead read = readGlb(report.exteriorFile);
    requireOk(read.status);
    REQUIRE(read.scene.instances.size() == 1);
    const NativeMesh& mesh = read.scene.meshes[read.scene.instances[0].mesh];
    CHECK(mesh.collision == AssemblyCollision::None);
    const std::vector<std::string> slots = meshSlotNames(mesh);
    CHECK(std::find(slots.begin(), slots.end(), "Window_Back") != slots.end());
    CHECK(std::find(slots.begin(), slots.end(), "Wall_Inside") == slots.end());
    CHECK(std::find(slots.begin(), slots.end(), "Chair") == slots.end());
    // Read and closed at once: a file still open here could not be replaced by the next export.
    const nlohmann::json data = nlohmann::json::parse(readTextFile(report.exteriorData));
    CHECK(data.at("format") == "plynth-export-exterior");
    CHECK(data.at("back_planes") == 1);
    CHECK(data.at("file") == "Room_Exterior.glb");
    CHECK(data.at("meshes").at(0).at("collision") == "none");
    // The building's own files are what they are without the switch.
    const ExportReport plain = runExport(f.request());
    requireOk(plain.status);
    CHECK(plain.exteriorFile.empty());
    CHECK_FALSE(fs::exists(report.exteriorFile));
}

TEST_CASE("the back plane lies at the inside edge of the opening and faces out", "[core][native][zones][nx339]") {
    const NativeScene scene = roomScene();
    const nativezone::Zones zones = nativezone::classifyZones(scene);
    const std::vector<nativezone::BackPlane> planes = nativezone::closeOpenings(scene, zones);
    REQUIRE(planes.size() == 1);
    for (const Float3& c : planes[0].corner) {
        CHECK(c.y == Approx(0.2f).margin(1e-4));
        CHECK(c.x >= 1.5f - 1e-4f);
        CHECK(c.x <= 2.5f + 1e-4f);
        CHECK(c.z >= 1.0f - 1e-4f);
        CHECK(c.z <= 2.0f + 1e-4f);
    }
    CHECK(planes[0].normal.y == Approx(-1.0f));
}

TEST_CASE("wall tops that go under a roof do not move the back planes", "[core][native][zones][hidden]") {
    NativeScene scene = roomScene();
    nativecut::MeshJoin under;
    face(under, "Exterior_Wall", {0, 0, -1}, {-0.5f, -0.5f, 3.0f}, {4.5f, -0.5f, 3.0f}, {4.5f, 4.5f, 3.0f}, {-0.5f, 4.5f, 3.0f});
    NativeInstance roof;
    roof.mesh = addSceneMesh(scene, under.finish("SM_Room_Roof"));
    roof.object = "f1_Roof_00";
    roof.kind = "roof";
    roof.floor = "f1";
    roof.group = "shell";
    scene.instances.push_back(roof);
    const std::vector<nativezone::BackPlane> before = nativezone::closeOpenings(scene, nativezone::classifyZones(scene));
    REQUIRE(before.size() == 1);
    // The four tops of the walls, two triangles each. The roof covers more than the walls, so it stays whole.
    const nativehidden::HiddenFacesRemoved removed = nativehidden::removeHiddenFaces(scene);
    CHECK(removed.triangles == 8);
    REQUIRE(removed.walls.size() == 8);
    for (const auto& triangle : removed.walls) {
        for (const Float3& p : triangle) CHECK(p.z == 3.0f);
    }
    const std::vector<nativezone::BackPlane> after = nativezone::closeOpenings(scene, nativezone::classifyZones(scene), removed.walls);
    REQUIRE(after.size() == 1);
    for (std::size_t c = 0; c < 4; ++c) CHECK(after[0].corner[c] == before[0].corner[c]);
}

TEST_CASE("the tunnel axis and back plane rules", "[core][native][zones][nx339]") {
    std::array<double, 2> axis{};
    REQUIRE(nativezone::tunnelAxis({{1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}}, axis));
    CHECK(std::fabs(axis[1]) == Approx(1.0));
    CHECK_FALSE(nativezone::tunnelAxis({{0, 0, 1}, {0, 0, -1}}, axis));
    const nativezone::BackPlane plane = nativezone::backPlaneOf({{1, 0.5, 1}, {2, 0.5, 1}, {2, 0.5, 2}, {1, 0.5, 2}}, {0, -1});
    CHECK(plane.normal.y == Approx(-1.0f));
    for (const Float3& c : plane.corner) CHECK(c.y == Approx(0.5f));
}

TEST_CASE("a link export sorts the shell into inside and outside groups and carries the outside only mesh", "[core][native][zones][export][nx339]") {
    Fixture f("zones-link");
    ExportRequest r = f.request();
    r.settings.profile = ExportProfile::Unreal;
    r.settings.shaping.splitInterior = true;
    r.settings.shaping.exteriorOnly = true;
    r.outputFolder = buildFolder(f.dir.path()) / "links" / "unreal" / "out";
    const ExportReport report = runExport(r);
    requireOk(report.status);
    CHECK(report.exteriorBackPlanes == 1);
    CHECK(report.exteriorTriangles > 0);
    const Json assembly = [&] {
        std::ifstream in(report.assemblyFile, std::ios::binary);
        return Json::parse(in);
    }();
    std::set<std::string> groups;
    bool outsideTag = false;
    bool insideTag = false;
    for (const Json& component : assembly.at("components")) {
        if (component.contains("group")) groups.insert(component.at("group").get<std::string>());
        if (component.contains("tags")) {
            for (const Json& tag : component.at("tags")) {
                insideTag = insideTag || tag == "Plynth.Inside";
                outsideTag = outsideTag || tag == "Plynth.Outside";
            }
        }
    }
    CHECK(groups.count("shell_inside") == 1);
    CHECK(groups.count("shell_outside") == 1);
    CHECK(groups.count("exterior") == 1);
    CHECK(insideTag);
    (void)outsideTag;
}

TEST_CASE("a library part of a link goes to the outside only building as itself and is never cut", "[core][native][zones][export]") {
    Fixture f("zones-link-asset");
    // A column outside the room and a stair asset that stands through its wall.
    NativeInstance column = f.scene.instances[3];
    column.object = "f1_c1_Column";
    column.kind = "column";
    column.id = "c1";
    column.transform[12] = -3.0;
    column.tags = {"Plynth.Library", "Library.Asset:stone_column"};
    column.library = NativeLibrarySource{"stone_column", "", "0123456789abcdef"};
    NativeInstance stair = column;
    stair.object = "f1_s1_Stair";
    stair.kind = "stair";
    stair.id = "s1";
    stair.transform[12] = 0.1;
    f.scene.instances.push_back(column);
    f.scene.instances.push_back(stair);
    requireOk(writeGlb(f.scene, buildFolder(f.dir.path()) / std::string(kBuildGlbFileName)));
    ExportRequest r = f.request();
    r.settings.profile = ExportProfile::Unreal;
    r.settings.shaping.splitInterior = true;
    r.settings.shaping.exteriorOnly = true;
    r.library = libraryPaths(f.dir.path() / "lib");
    r.outputFolder = buildFolder(f.dir.path()) / "links" / "unreal" / "out";
    const ExportReport report = runExport(r);
    requireOk(report.status);
    std::ifstream in(report.assemblyFile, std::ios::binary);
    const nlohmann::json assembly = nlohmann::json::parse(in);
    int placed = 0;
    int outside = 0;
    for (const nlohmann::json& component : assembly.at("components")) {
        if (!component.contains("tags")) continue;
        bool library = false;
        for (const nlohmann::json& tag : component.at("tags")) library = library || tag == "Library.Asset:stone_column";
        if (!library) continue;
        CHECK(component.at("group") == "props");
        placed += component.contains("instances") ? static_cast<int>(component.at("instances").size()) : 1;
        for (const nlohmann::json& tag : component.at("tags")) outside += tag == "Plynth.Outside" ? 1 : 0;
    }
    CHECK(placed == 2);
    CHECK(outside >= 1);
    // The outside mesh of the building has none of the asset's slots.
    for (const nlohmann::json& mesh : assembly.at("meshes")) {
        if (mesh.at("role") != "exterior") continue;
        for (const nlohmann::json& slot : mesh.at("slots")) CHECK((slot != "wall" && slot != "trim"));
    }
}

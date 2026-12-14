#include "RoomFixtures.h"
#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/Export.h>
#include <plynth/core/ExportAssembly.h>
#include <plynth/core/GameplayData.h>
#include <plynth/core/LightBudgetPlan.h>
#include <plynth/core/LightOutput.h>
#include <plynth/core/LightReach.h>
#include <plynth/core/LightStrips.h>
#include <plynth/core/Rooms.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// Turns the ordered JSON core writes into the plain JSON the validator takes.
nlohmann::json plain(const Json& json)
{
    return nlohmann::json::parse(json.dump());
}

// A hash of 40 hex digits made of one digit.
std::string hashOf(char digit)
{
    return std::string(40, digit);
}

// A transform at a place.
AssemblyTransform at(double x, double y, double z, double turn = 0.0)
{
    AssemblyTransform t;
    t.location = {x, y, z};
    t.rotationZDegrees = turn;
    return t;
}

// An assembly with one of everything.
ExportAssembly fullAssembly()
{
    ExportAssembly a;
    a.building = "My_Flat";
    AssemblyMesh shell;
    shell.id = "shell_f1";
    shell.role = AssemblyMeshRole::Shell;
    shell.file = "Shell/SM_My_Flat_Shell_f1.fbx";
    shell.asset = "SM_My_Flat_Shell_f1";
    shell.folder = "Meshes/Shell";
    shell.hash = hashOf('a');
    shell.slotNames = {"Wall_Outside", "Wall_Inside"};
    shell.collision = AssemblyCollision::Ucx;
    AssemblyMesh kit = shell;
    kit.id = "kit:Wall_300x300x20_a1b2c3d4e5f6";
    kit.role = AssemblyMeshRole::Kit;
    kit.file = "Kit/SM_Kit_Wall_300x300x20_a1b2c3d4e5f6.fbx";
    kit.asset = "SM_Kit_Wall_300x300x20_a1b2c3d4e5f6";
    kit.folder = "Kit/Wall";
    kit.hash = hashOf('b');
    kit.changed = false;
    kit.slotNames = {"S0", "S1"};
    AssemblyMesh leaf = shell;
    leaf.id = "opening_o3_leaf";
    leaf.role = AssemblyMeshRole::Opening;
    leaf.asset = "SM_My_Flat_Door_ab12cd";
    leaf.folder = "Meshes/Openings";
    leaf.hash = hashOf('c');
    leaf.translucent = true;
    leaf.collision = AssemblyCollision::Box;
    a.meshes = {shell, kit, leaf};
    a.materials = {{"brick_red", hashOf('d'), false}, {"plaster", hashOf('e'), true}};
    a.textures = {{"Textures/T_brick_red_C.png", hashOf('f'), false}};

    AssemblyComponent mesh;
    mesh.name = "Shell_f1";
    mesh.kind = AssemblyComponentKind::Mesh;
    mesh.mesh = "shell_f1";
    mesh.materials = {"brick_red", "plaster"};
    mesh.transform = at(0, 0, 0);
    mesh.customData = {1, 1, 1, 0, 0};
    mesh.maxDistance = 120.5;
    mesh.group = "shell";

    AssemblyComponent instanced;
    instanced.name = "Kit_Wall_300x300x20_a1b2c3d4e5f6_0";
    instanced.kind = AssemblyComponentKind::Instanced;
    instanced.mesh = "kit:Wall_300x300x20_a1b2c3d4e5f6";
    instanced.materials = {"brick_red", "plaster"};
    AssemblyInstance first;
    first.transform = at(1, 2, 0, 90);
    first.customData = {1, 1, 1, 0.25, 0};
    AssemblyInstance second;
    second.transform = at(4, 2, 0);
    second.transform.rotation = Vec3{0, 15, 90};
    second.transform.scale = {1, 1, 1.5};
    instanced.instances = {first, second};
    instanced.group = "shell";

    AssemblyComponent door;
    door.name = "Door_o3";
    door.kind = AssemblyComponentKind::Door;
    door.opening = "o3";
    door.transform = at(2, 0, 0, 180);
    door.leafMesh = "opening_o3_leaf";
    door.hinge = {1.5, 0, 0};
    door.openAngle = 90;
    door.group = "openings";
    door.tags = {"Plynth.Door"};

    AssemblyComponent window = door;
    window.name = "Window_o4";
    window.kind = AssemblyComponentKind::Window;
    window.opening = "o4";
    window.leafMesh.clear();
    window.tags = {"Plynth.Window"};

    AssemblyComponent light;
    light.name = "Light_l4";
    light.kind = AssemblyComponentKind::Light;
    light.light = AssemblyLightKind::Spot;
    light.transform = at(2, 3, 2.4);
    light.intensityLm = 800;
    light.color = {1.0, 0.9, 0.8};
    light.radius = 6;
    light.coneAngles = {15.0, 30.0};
    light.castShadows = true;
    light.fixture = "i12";
    light.group = "props";
    light.tags = {"Plynth.Light"};

    AssemblyComponent rect = light;
    rect.name = "Light_l5";
    rect.light = AssemblyLightKind::Rect;
    rect.rectSize = {2.5, 0.02};
    rect.coneAngles = {20.0, 40.0};
    rect.fixture.clear();

    AssemblyComponent spline;
    spline.name = "Footprint";
    spline.kind = AssemblyComponentKind::Spline;
    spline.points = {{0, 0, 0}, {6, 0, 0}, {6, 4, 0}, {0, 4, 0}};
    spline.closed = true;
    spline.tags = {"PCG.Footprint"};

    AssemblyComponent marker;
    marker.name = "FrontDoor";
    marker.kind = AssemblyComponentKind::Marker;
    marker.transform = at(2, 0, 0, 180);
    marker.tags = {"PCG.FrontDoor"};

    a.components = {mesh, instanced, door, window, light, spline, marker, rect};
    a.tags = {"Plynth.Building", "Style.Cottage"};
    a.budgets = AssemblyBudgets{32, std::nullopt};
    return a;
}

}

TEST_CASE("the assembly constants and names", "[core][assembly]")
{
    CHECK(kExportAssemblySuffix == "_assembly.json");
    CHECK(kExportAssemblyFormat == "plynth-export-assembly");
    CHECK(kExportAssemblyVersion == 1);
    for (const AssemblyMeshRole role : {AssemblyMeshRole::Shell, AssemblyMeshRole::Part, AssemblyMeshRole::Opening, AssemblyMeshRole::Kit,
                                        AssemblyMeshRole::Library, AssemblyMeshRole::Far, AssemblyMeshRole::Exterior}) {
        REQUIRE(assemblyMeshRoleFromName(assemblyMeshRoleName(role)) == role);
    }
    for (const AssemblyCollision c : {AssemblyCollision::Ucx, AssemblyCollision::Box, AssemblyCollision::Convex, AssemblyCollision::None}) {
        REQUIRE(assemblyCollisionFromName(assemblyCollisionName(c)) == c);
    }
    for (const AssemblyComponentKind k : {AssemblyComponentKind::Mesh, AssemblyComponentKind::Instanced, AssemblyComponentKind::Door,
                                          AssemblyComponentKind::Window, AssemblyComponentKind::Light, AssemblyComponentKind::Spline,
                                          AssemblyComponentKind::Marker}) {
        REQUIRE(assemblyComponentKindFromName(assemblyComponentKindName(k)) == k);
    }
    for (const AssemblyLightKind k : {AssemblyLightKind::Point, AssemblyLightKind::Spot, AssemblyLightKind::Rect}) {
        REQUIRE(assemblyLightKindFromName(assemblyLightKindName(k)) == k);
    }
    CHECK_FALSE(assemblyMeshRoleFromName("roof"));
    CHECK_FALSE(assemblyCollisionFromName("sphere"));
    CHECK_FALSE(assemblyComponentKindFromName("decal"));
    CHECK_FALSE(assemblyLightKindFromName("sun"));
}

TEST_CASE("an assembly with every component kind round trips and fits its schema", "[core][assembly]")
{
    const ExportAssembly assembly = fullAssembly();
    const Json json = exportAssemblyToJson(assembly);
    CHECK(json["format"] == "plynth-export-assembly");
    CHECK(json["version"] == 1);
    INFO(schemaProblem("export-assembly.schema.json", plain(json)));
    REQUIRE(schemaProblem("export-assembly.schema.json", plain(json)).empty());

    CHECK(json["components"][0]["transform"]["location"] == Json::array({0.0, 0.0, 0.0}));
    CHECK_FALSE(json["components"][0]["transform"].contains("rotation"));
    CHECK(json["components"][1]["instances"][1]["transform"]["rotation"] == Json::array({0.0, 15.0, 90.0}));
    CHECK(json["components"][2]["leaf_mesh"] == "opening_o3_leaf");
    CHECK(json["components"][3]["leaf_mesh"].is_null());
    CHECK(json["components"][4]["fixture"] == "i12");
    CHECK(json["components"][4]["cone_angles"] == Json::array({15.0, 30.0}));
    CHECK_FALSE(json["components"][4].contains("rect_size"));
    CHECK(json["components"][7]["rect_size"] == Json::array({2.5, 0.02}));
    CHECK_FALSE(json["components"][7].contains("cone_angles"));
    CHECK_FALSE(json["components"][5].contains("group"));
    CHECK(json["budgets"] == Json{{"lights", 32}, {"shadowed_lights", nullptr}});

    const ExportAssemblyRead read = exportAssemblyFromJson(json);
    requireOk(read.status);
    CHECK(read.assembly == assembly);
    CHECK(exportAssemblyToJson(read.assembly) == json);
}

TEST_CASE("the assembly takes its light budgets from the project budget", "[core][assembly]")
{
    Project project = squareProjectWithWalls();
    project.settings.name = "My Flat";

    CHECK_FALSE(makeExportAssembly(ExportReport{}, nullptr, project).budgets);

    project.settings.budget.lights = 24;
    ExportAssembly made = makeExportAssembly(ExportReport{}, nullptr, project);
    REQUIRE(made.budgets);
    CHECK(made.budgets->lights == 24);
    CHECK_FALSE(made.budgets->shadowedLights);
    CHECK(exportAssemblyToJson(made)["budgets"] == Json{{"lights", 24}, {"shadowed_lights", nullptr}});

    project.settings.budget.lights.reset();
    project.settings.budget.shadowLights = 6;
    made = makeExportAssembly(ExportReport{}, nullptr, project);
    REQUIRE(made.budgets);
    CHECK_FALSE(made.budgets->lights);
    CHECK(made.budgets->shadowedLights == 6);

    project.settings.budget.lights = 20;
    made = makeExportAssembly(ExportReport{}, nullptr, project);
    CHECK(*made.budgets == AssemblyBudgets{20, 6});
    const ExportAssemblyRead read = exportAssemblyFromJson(exportAssemblyToJson(made));
    requireOk(read.status);
    CHECK(read.assembly == made);
}

TEST_CASE("an export with nothing written has no meshes and still round trips", "[core][assembly]")
{
    Project project = squareProjectWithWalls();
    project.settings.name = "My Flat";
    const ExportAssembly made = makeExportAssembly(ExportReport{}, nullptr, project);
    CHECK(made.building == "My_Flat");
    CHECK(made.meshes.empty());
    CHECK(made.materials.empty());
    CHECK(made.textures.empty());
    REQUIRE_FALSE(made.tags.empty());
    CHECK(made.tags.front() == "Plynth.Building");
    CHECK(std::find(made.tags.begin(), made.tags.end(), "Floors.1") != made.tags.end());
    CHECK_FALSE(made.budgets);
    for (const AssemblyComponent& c : made.components) {
        CHECK((c.kind == AssemblyComponentKind::Spline || c.kind == AssemblyComponentKind::Marker || c.kind == AssemblyComponentKind::Light));
    }

    const Json json = exportAssemblyToJson(made);
    CHECK(json["budgets"].is_null());
    REQUIRE(schemaProblem("export-assembly.schema.json", plain(json)).empty());
    const ExportAssemblyRead read = exportAssemblyFromJson(json);
    requireOk(read.status);
    CHECK(read.assembly == made);
}

TEST_CASE("an assembly file is written, read back and refused when it breaks a rule", "[core][assembly]")
{
    TempDir tmp("assembly-file");
    const fs::path file = tmp.path() / "export" / ("My_Flat" + std::string(kExportAssemblySuffix));
    const ExportAssembly assembly = fullAssembly();
    requireOk(writeExportAssembly(file, assembly));
    const ExportAssemblyRead read = readExportAssembly(file);
    requireOk(read.status);
    CHECK(read.assembly == assembly);
    CHECK(schemaProblem("export-assembly.schema.json", nlohmann::json::parse(readTextFile(file))).empty());

    CHECK(readExportAssembly(tmp.path() / "nothing.json").status.code == ErrorCode::NotFound);
    std::ofstream(file, std::ios::binary) << "not json";
    CHECK(readExportAssembly(file).status.code == ErrorCode::BadFile);
}

TEST_CASE("the assembly reader names the first bad value", "[core][assembly]")
{
    const Json good = exportAssemblyToJson(fullAssembly());
    const auto where = [&](const std::function<void(Json&)>& change, bool schemaToo = true) {
        Json json = good;
        change(json);
        const ExportAssemblyRead read = exportAssemblyFromJson(json);
        CHECK(read.status.code == ErrorCode::BadFile);
        // The schema refuses the same file the reader does, except for the rules only the reader can check.
        if (schemaToo) CHECK_FALSE(schemaProblem("export-assembly.schema.json", plain(json)).empty());
        return read.status.where;
    };
    CHECK(where([](Json& j) { j["meshes"][1]["id"] = "shell_f1"; }, false) == "/meshes/1/id");
    CHECK(where([](Json& j) { j["meshes"][0]["hash"] = "abc"; }) == "/meshes/0/hash");
    CHECK(where([](Json& j) { j["meshes"][0]["role"] = "wall"; }) == "/meshes/0/role");
    CHECK(where([](Json& j) { j["meshes"][0]["collision"] = "sphere"; }) == "/meshes/0/collision");
    CHECK(where([](Json& j) { j["meshes"][0]["extra"] = 1; }) == "/meshes/0/extra");
    CHECK(where([](Json& j) { j["materials"][0].erase("changed"); }) == "/materials/0/changed");
    CHECK(where([](Json& j) { j["components"][1]["name"] = "Shell_f1"; }, false) == "/components/1/name");
    CHECK(where([](Json& j) { j["components"][0]["mesh"] = "missing"; }, false) == "/components/0/mesh");
    CHECK(where([](Json& j) { j["components"][2]["leaf_mesh"] = "missing"; }, false) == "/components/2/leaf_mesh");
    CHECK(where([](Json& j) { j["components"][0]["group"] = "roof"; }) == "/components/0/group");
    CHECK(where([](Json& j) { j["components"][0].erase("group"); }) == "/components/0/group");
    CHECK(where([](Json& j) { j["components"][0]["max_distance"] = -1; }) == "/components/0/max_distance");
    CHECK(where([](Json& j) { j["components"][0]["transform"]["scale"] = Json::array({1, 1}); }) == "/components/0/transform/scale");
    CHECK(where([](Json& j) { j["components"][4]["light"] = "sun"; }) == "/components/4/light");
    CHECK(where([](Json& j) { j["components"][4]["color"] = Json::array({2, 0, 0}); }) == "/components/4/color");
    CHECK(where([](Json& j) { j["components"][5]["closed"] = "yes"; }) == "/components/5/closed");
    CHECK(where([](Json& j) { j["components"][4]["cone_angles"] = Json::array({40, 20}); }, false) == "/components/4/cone_angles");
    CHECK(where([](Json& j) { j["components"][7]["rect_size"] = Json::array({0, 1}); }) == "/components/7/rect_size");
    CHECK(where([](Json& j) { j["components"][6]["points"] = Json::array(); }) == "/components/6/points");
    CHECK(where([](Json& j) { j["components"][0]["kind"] = "decal"; }) == "/components/0/kind");
    CHECK(where([](Json& j) { j["budgets"]["lights"] = -2; }) == "/budgets/lights");
    CHECK(where([](Json& j) { j["extra"] = 1; }) == "/extra");
    CHECK(where([](Json& j) { j["format"] = "other"; }) == "/format");

    Json newer = good;
    newer["version"] = 2;
    CHECK(exportAssemblyFromJson(newer).status.code == ErrorCode::UnsupportedVersion);
    Json zero = good;
    zero["version"] = 0;
    CHECK(exportAssemblyFromJson(zero).status.code == ErrorCode::BadFile);
    CHECK(exportAssemblyFromJson(Json::array()).status.code == ErrorCode::BadFile);
}

namespace {

// Writes a text file, making its folder first.
void writeText(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}

// A matrix row by row for a copy turned by a quarter turn about Z and moved to x, y, z.
Json quarterTurnAt(double x, double y, double z)
{
    return Json::array({0, -1, 0, x, 1, 0, 0, y, 0, 0, 1, z, 0, 0, 0, 1});
}

// The split house with rooms r1 and r2, an outer door o2 on wall w1, and a light marker.
Project houseProject()
{
    Project p = test::splitHouseProject();
    p.settings.name = "My Flat";
    Floor& f = p.plan.floors[0];
    Room r1;
    r1.id = "r1";
    r1.walls = {"w1", "w7", "w5", "w6"};
    Room r2;
    r2.id = "r2";
    r2.walls = {"w2", "w3", "w4", "w7"};
    f.rooms = {r1, r2};
    Opening door;
    door.id = "o2";
    door.wall = "w1";
    door.type = OpeningType::Door;
    door.offset = 1.5;
    door.width = 0.9;
    door.height = 2.1;
    f.openings = {door};
    LightMarker marker;
    marker.id = "l1";
    marker.room = "r1";
    marker.x = 1.5;
    marker.y = 2.0;
    marker.z = 2.4;
    f.lights = {marker};
    return p;
}

// The files and report of an export of the house: a shell file with two meshes, a parts file with one part model placed
// twice and one library asset, the materials, the openings file and one texture. Files go into dir.
ExportReport houseReport(const fs::path& dir, const std::string& shellHash = std::string(40, 'a'))
{
    ExportReport report;
    report.reportFile = dir / "export_report.json";
    report.materialsFile = dir / "My_Flat_materials.json";
    report.partsData = dir / "My_Flat_parts.json";
    report.texturesFolder = dir / "Textures";

    ExportFileOutput shell;
    shell.group = "structure";
    shell.file = "My_Flat.fbx";
    ExportMeshOutput floor1;
    floor1.name = "SM_My_Flat_f1";
    floor1.slotCount = 2;
    floor1.triangles = 100;
    floor1.hash = shellHash;
    floor1.slotNames = {"Wall_Outside", "Wall_Inside"};
    floor1.collision = "ucx";
    ExportMeshOutput glass;
    glass.name = "SM_My_Flat_f1_Glass";
    glass.slotCount = 1;
    glass.triangles = 8;
    glass.translucent = true;
    glass.hash = std::string(40, 'b');
    glass.slotNames = {"Glass"};
    shell.meshes = {glass, floor1};
    ExportFileOutput parts;
    parts.group = "structure";
    parts.file = "My_Flat_Parts.fbx";
    parts.role = "parts";
    ExportMeshOutput column;
    column.name = "SM_My_Flat_Column_cccccc";
    column.slotCount = 1;
    column.triangles = 60;
    column.hash = std::string(40, 'c');
    column.slotNames = {"Wall_Inside"};
    column.collision = "box";
    parts.meshes = {column};
    report.fileOutputs = {shell, parts};

    ExportTextureOutput texture;
    texture.file = "T_Plaster_BaseColor.png";
    texture.bytes = 12;
    texture.hash = std::string(40, 'd');
    report.budget.textures = {texture};

    writeText(report.materialsFile,
              R"({"materials": [{"key": "BrickRed", "material": "brick_red"}, {"key": "Plaster", "material": "plaster"}, {"key": "Glass", "material": null}],
                  "slots": [{"slot": "Wall_Outside", "material": "BrickRed"}, {"slot": "Wall_Inside", "material": "Plaster"}, {"slot": "Glass", "material": "Glass"}]})");
    Json partsFile = Json::object();
    partsFile["format"] = "plynth-export-instances";
    partsFile["version"] = 1;
    partsFile["building"] = "My_Flat";
    partsFile["file"] = "My_Flat_Parts.fbx";
    partsFile["frame"] = Json{{"units", "metres"}, {"up", "z"}};
    Json model = Json{{"mesh", "SM_My_Flat_Column_cccccc"}, {"asset", "part_column"}, {"kind", "part"}, {"mirrored", false},
                      {"slots", 1}, {"triangles", 60},
                      {"model", Json{{"kind", "column"}, {"hash", std::string(40, 'c')}, {"collision", "box"}}},
                      {"placements", Json::array({Json{{"id", "c1"}, {"group", "structure"}, {"matrix", quarterTurnAt(1, 2, 0)}},
                                                  Json{{"id", "c2"}, {"group", "structure"}, {"matrix", quarterTurnAt(4, 2, 0)}}})}};
    Json library = Json{{"mesh", "Armchair"}, {"asset", "armchair"}, {"kind", "item"}, {"library", Json{{"asset", "armchair"}, {"variant", ""}}},
                        {"mirrored", false}, {"slots", 2}, {"triangles", 3000},
                        {"placements", Json::array({Json{{"id", "i1"}, {"group", "furniture"}, {"matrix", quarterTurnAt(2, 1, 0)}}})}};
    partsFile["meshes"] = Json::array({model, library});
    writeText(report.partsData, partsFile.dump(2));
    writeText(dir / "My_Flat_openings.json",
              R"({"format": "plynth-openings", "version": 1, "unit": "m", "file": "My_Flat_Openings.fbx", "pieces": [
                  {"mesh": "SM_My_Flat_Door_o2_Leaf", "opening": "o2", "kind": "door", "part": "leaf", "hinge": [1.0, 0.0, 0.0],
                   "axis": [0, 0, 1], "open_angle": 90, "size": [0.9, 0.04, 2.1], "triangles": 12}]})");
    return report;
}

// Finds a component by name; fails the test when there is none.
const AssemblyComponent& componentNamed(const ExportAssembly& assembly, const std::string& name)
{
    for (const AssemblyComponent& c : assembly.components) {
        if (c.name == name) return c;
    }
    FAIL("no component named " << name);
    return assembly.components.front();
}

// Finds a mesh by id; fails the test when there is none.
const AssemblyMesh& meshWithId(const ExportAssembly& assembly, const std::string& id)
{
    for (const AssemblyMesh& m : assembly.meshes) {
        if (m.id == id) return m;
    }
    FAIL("no mesh with id " << id);
    return assembly.meshes.front();
}

}

TEST_CASE("light strips export at realistic lumens, with ranges inside their room and shadows along walls", "[core][assembly][lights]")
{
    TempDir tmp("assembly-strips");
    Project project = houseProject();
    LightStrip cove;
    cove.id = "ls1";
    cove.kind = LightStripKind::Cove;
    cove.points = {{0.5, 0.5}, {2.5, 0.5}, {2.5, 2.0}};
    cove.z = 2.4;
    cove.power = 16.0;
    LightStrip soffit = cove;
    soffit.id = "ls2";
    soffit.kind = LightStripKind::Soffit;
    soffit.points = {{0.5, -1.0}, {3.5, -1.0}};
    project.plan.floors[0].lightStrips = {cove, soffit};
    const ExportReport report = houseReport(tmp.path());
    const ExportAssembly assembly = makeExportAssembly(report, nullptr, project);

    // 16 W a metre would be 1600 lm a metre; a cove gives at most 300, so 2 m give 600 lm, not 3200.
    const AssemblyComponent& inside = componentNamed(assembly, "Light_ls1_1");
    CHECK(inside.light == AssemblyLightKind::Rect);
    CHECK_THAT(inside.intensityLm, Catch::Matchers::WithinAbs(600.0, 1e-6));
    CHECK(inside.castShadows);
    CHECK(inside.radius >= kMinLightReach);
    CHECK(inside.radius <= lightReach(600.0) + 1e-6);
    CHECK(std::find(inside.tags.begin(), inside.tags.end(), "Room:r1") != inside.tags.end());

    const AssemblyComponent& outside = componentNamed(assembly, "Light_ls2_1");
    CHECK_THAT(outside.intensityLm, Catch::Matchers::WithinAbs(900.0, 1e-6));
    CHECK(outside.castShadows);
    // Outside every room a light reaches no further than the outdoor cap (issue 288); this one shines straight down.
    CHECK_THAT(outside.radius, Catch::Matchers::WithinAbs(kOutdoorLightReach, 1e-6));
    CHECK(std::find(outside.tags.begin(), outside.tags.end(), "Room:Outside") != outside.tags.end());

    // A cove shines up and a soffit down; both lie along their piece, the cove's second piece along Y.
    const auto axes = [](const AssemblyComponent& c) {
        REQUIRE(c.transform.rotation.has_value());
        const Vec3 r = *c.transform.rotation;
        CHECK_THAT(r.x, Catch::Matchers::WithinAbs(0.0, 1e-9));
        const double pitch = r.y * 3.14159265358979323846 / 180.0;
        const double yaw = r.z * 3.14159265358979323846 / 180.0;
        return std::pair<Vec3, Vec3>{Vec3{std::cos(yaw) * std::cos(pitch), std::sin(yaw) * std::cos(pitch), -std::sin(pitch)},
                                     Vec3{-std::sin(yaw), std::cos(yaw), 0.0}};
    };
    const auto [coveFacing, coveWidth] = axes(inside);
    CHECK_THAT(coveFacing.z, Catch::Matchers::WithinAbs(1.0, 1e-9));
    CHECK_THAT(std::abs(coveWidth.x), Catch::Matchers::WithinAbs(1.0, 1e-9));
    const auto [soffitFacing, soffitWidth] = axes(outside);
    CHECK_THAT(soffitFacing.z, Catch::Matchers::WithinAbs(-1.0, 1e-9));
    CHECK_THAT(std::abs(soffitWidth.x), Catch::Matchers::WithinAbs(1.0, 1e-9));
    const auto [turnedFacing, turnedWidth] = axes(componentNamed(assembly, "Light_ls1_2"));
    CHECK_THAT(turnedFacing.z, Catch::Matchers::WithinAbs(1.0, 1e-9));
    CHECK_THAT(std::abs(turnedWidth.y), Catch::Matchers::WithinAbs(1.0, 1e-9));
    CHECK_THAT(componentNamed(assembly, "Light_ls1_2").rectSize[0], Catch::Matchers::WithinAbs(1.5, 1e-9));
}

namespace {

// The light plan an Unreal Engine send works out for a project (Export.cpp), with the link's default rules.
LightBudgetPlan unrealLights(const Project& project, const LightBudget& budget = {})
{
    const BuildPlan geometry = makeBuildPlan(project, BuildAssetSource{});
    std::vector<GameplayLight> lights = planLights(project.plan);
    for (GameplayLight& l : planStripLights(project.plan, geometry.stripLights)) lights.push_back(std::move(l));
    for (GameplayLight& l : planSpotLights(project.plan, geometry.spotLights)) lights.push_back(std::move(l));
    LightRules rules;
    rules.unreal = true;
    return planLightBudget(gameplayData(project.settings.name, project.plan, geometry.floors, lights), budget, rules);
}

}

TEST_CASE("an Unreal light plan makes strips glow only, keeps one shadow per room and turns wall lamps from their wall", "[core][assembly][lights]")
{
    TempDir tmp("assembly-light-roles");
    Project project = houseProject();
    LightStrip cove;
    cove.id = "ls1";
    cove.kind = LightStripKind::Cove;
    cove.points = {{0.5, 0.5}, {2.5, 0.5}, {2.5, 2.0}};
    cove.z = 2.4;
    cove.power = 16.0;
    project.plan.floors[0].lightStrips = {cove};
    LightMarker lamp;
    lamp.id = "l9";
    lamp.kind = LightKind::Wall;
    lamp.x = 1.0;
    lamp.y = -0.1;
    lamp.z = 1.8;
    project.plan.floors[0].lights.push_back(lamp);
    const ExportReport report = houseReport(tmp.path());
    writeText(report.materialsFile,
              R"({"materials": [{"key": "BrickRed", "material": "brick_red"}, {"key": "Plaster", "material": "plaster"}, {"key": "Glass", "material": null}, {"key": "LightStrip", "material": null}],
                  "slots": [{"slot": "Wall_Outside", "material": "BrickRed"}, {"slot": "Wall_Inside", "material": "Plaster"}, {"slot": "Glass", "material": "Glass"}, {"slot": "Light_Strip", "material": "LightStrip"}]})");

    const LightBudgetPlan lights = unrealLights(project);
    const ExportAssembly assembly = makeExportAssembly(report, nullptr, project, BuildAssetSource{}, &lights);

    // The cove is an accent: no light component, only its glow at the luminance that gives 300 lm a metre.
    for (const AssemblyComponent& c : assembly.components) CHECK(c.name.rfind("Light_ls1", 0) != 0);
    REQUIRE(assembly.glow.size() == 1);
    CHECK(assembly.glow[0].light == "ls1");
    CHECK(assembly.glow[0].material == "LightStrip");
    CHECK_THAT(assembly.glow[0].nits, Catch::Matchers::WithinAbs(glowNits(300.0, kStripWidth), 1e-3));

    // The ceiling light is r1's main light and keeps its shadow; the wall lamp outside shines away from the wall,
    // tilted down, without a shadow, and reaches no further than the outdoor cap.
    CHECK(componentNamed(assembly, "Light_l1").castShadows);
    const AssemblyComponent& sconce = componentNamed(assembly, "Light_l9");
    CHECK(sconce.light == AssemblyLightKind::Spot);
    CHECK_FALSE(sconce.castShadows);
    CHECK(sconce.radius <= kOutdoorLightReach + 1e-9);
    CHECK_THAT(sconce.transform.rotationZDegrees, Catch::Matchers::WithinAbs(90.0, 1e-6));
    REQUIRE(sconce.transform.rotation.has_value());
    CHECK_THAT(sconce.transform.rotation->y, Catch::Matchers::WithinAbs(30.0, 1e-6));
    CHECK_THAT(sconce.coneAngles[1], Catch::Matchers::WithinAbs(75.0, 1e-9));
    CHECK(assembly.shadowOverlap == 1);

    const Json json = exportAssemblyToJson(assembly);
    INFO(schemaProblem("export-assembly.schema.json", plain(json)));
    REQUIRE(schemaProblem("export-assembly.schema.json", plain(json)).empty());
    CHECK(json["glow"][0]["material"] == "LightStrip");
    CHECK(json["shadow_overlap"] == 1);
    const ExportAssemblyRead read = exportAssemblyFromJson(json);
    requireOk(read.status);
    CHECK(read.assembly == assembly);

    // The strip's own real light choice brings its light back, without a shadow; a chosen range wins over the reach.
    LightBudget own;
    own.perLight["ls1"] = LightChoice{std::nullopt, std::nullopt, std::nullopt, true};
    own.perLight["l1"] = LightChoice{std::nullopt, 2.5};
    const LightBudgetPlan chosen = unrealLights(project, own);
    const ExportAssembly real = makeExportAssembly(report, nullptr, project, BuildAssetSource{}, &chosen);
    CHECK(real.glow.empty());
    CHECK_FALSE(componentNamed(real, "Light_ls1_1").castShadows);
    CHECK_THAT(componentNamed(real, "Light_l1").radius, Catch::Matchers::WithinAbs(2.5, 1e-9));

    // Without a plan every strip is a real light and the shadows follow the kind, as before.
    const ExportAssembly byKind = makeExportAssembly(report, nullptr, project);
    CHECK(componentNamed(byKind, "Light_ls1_1").castShadows);
    CHECK(byKind.glow.empty());
    CHECK(byKind.shadowOverlap >= 2);
}

TEST_CASE("an assembly file without glow or a shadow overlap reads as none", "[core][assembly][lights]")
{
    TempDir tmp("assembly-old-lights");
    const ExportAssembly assembly = makeExportAssembly(houseReport(tmp.path()), nullptr, houseProject());
    Json json = exportAssemblyToJson(assembly);
    json.erase("shadow_overlap");
    const ExportAssemblyRead read = exportAssemblyFromJson(json);
    requireOk(read.status);
    CHECK(read.assembly.shadowOverlap == 0);
    CHECK(read.assembly.glow.empty());
    json["glow"] = Json::array({Json{{"light", "ls1"}, {"material", nullptr}, {"nits", -1.0}}});
    CHECK(exportAssemblyFromJson(json).status.code == ErrorCode::BadFile);
}

TEST_CASE("a sample building gives its shell, part, library, door, light, footprint and front door components", "[core][assembly]")
{
    TempDir tmp("assembly-make");
    const Project project = houseProject();
    const ExportReport report = houseReport(tmp.path());
    const ExportAssembly assembly = makeExportAssembly(report, nullptr, project);

    CHECK(assembly.building == "My_Flat");
    CHECK(assembly.tags == std::vector<std::string>{"Plynth.Building", "Size.Small", "Floors.1"});

    const AssemblyMesh& shell = meshWithId(assembly, "shell_My_Flat_f1");
    CHECK(shell.role == AssemblyMeshRole::Shell);
    CHECK(shell.file == "My_Flat.fbx");
    CHECK(shell.asset == "SM_My_Flat_f1");
    CHECK(shell.folder == "Meshes/Shell");
    CHECK(shell.hash == std::string(40, 'a'));
    CHECK(shell.slotNames == std::vector<std::string>{"Wall_Outside", "Wall_Inside"});
    CHECK(shell.collision == AssemblyCollision::Ucx);
    const AssemblyMesh& glass = meshWithId(assembly, "shell_My_Flat_f1_Glass");
    CHECK(glass.translucent);
    CHECK(glass.collision == AssemblyCollision::None);

    const AssemblyComponent& floorComponent = componentNamed(assembly, "Shell_f1");
    CHECK(floorComponent.kind == AssemblyComponentKind::Mesh);
    CHECK(floorComponent.group == "shell");
    CHECK(floorComponent.materials == std::vector<std::string>{"BrickRed", "Plaster"});
    CHECK(componentNamed(assembly, "Shell_f1_Glass").materials == std::vector<std::string>{"Glass"});

    const AssemblyMesh& column = meshWithId(assembly, "part_column_cccccc");
    CHECK(column.role == AssemblyMeshRole::Part);
    CHECK(column.file == "My_Flat_Parts.fbx");
    CHECK(column.folder == "Meshes/Parts");
    CHECK(column.collision == AssemblyCollision::Box);
    const AssemblyComponent& columns = componentNamed(assembly, "Part_cccccc_0");
    CHECK(columns.kind == AssemblyComponentKind::Instanced);
    CHECK(columns.group == "props");
    REQUIRE(columns.instances.size() == 2);
    CHECK_THAT(columns.instances[0].transform.rotationZDegrees, Catch::Matchers::WithinAbs(90.0, 1e-9));
    CHECK_THAT(columns.instances[1].transform.location.x, Catch::Matchers::WithinAbs(4.0, 1e-9));
    CHECK_FALSE(columns.instances[0].transform.rotation.has_value());

    const AssemblyMesh& armchair = meshWithId(assembly, "library:armchair");
    CHECK(armchair.role == AssemblyMeshRole::Library);
    CHECK(armchair.collision == AssemblyCollision::Ucx);
    const AssemblyComponent& lib = componentNamed(assembly, "Lib_armchair_0");
    CHECK(lib.kind == AssemblyComponentKind::Instanced);
    CHECK(std::find(lib.tags.begin(), lib.tags.end(), "Library.Asset:armchair") != lib.tags.end());

    const AssemblyComponent& door = componentNamed(assembly, "Door_o2");
    CHECK(door.kind == AssemblyComponentKind::Door);
    CHECK(door.group == "openings");
    CHECK(door.leafMesh == "opening_SM_My_Flat_Door_o2_Leaf");
    CHECK(door.hinge == Vec3{1.0, 0.0, 0.0});
    CHECK(door.openAngle == 90.0);
    CHECK(meshWithId(assembly, door.leafMesh).role == AssemblyMeshRole::Opening);
    CHECK(door.tags.front() == "Plynth.Door");
    CHECK(std::find(door.tags.begin(), door.tags.end(), "Room:r1") != door.tags.end());
    CHECK(std::find(door.tags.begin(), door.tags.end(), "Room:Outside") != door.tags.end());

    const AssemblyComponent& light = componentNamed(assembly, "Light_l1");
    CHECK(light.kind == AssemblyComponentKind::Light);
    CHECK(light.light == AssemblyLightKind::Point);
    CHECK_THAT(light.transform.location.x, Catch::Matchers::WithinAbs(1.5, 1e-9));
    CHECK_THAT(light.transform.location.z, Catch::Matchers::WithinAbs(2.4, 1e-9));
    CHECK(light.tags == std::vector<std::string>{"Plynth.Light", "Room:r1"});
    const Floor& ground = project.plan.floors[0];
    CHECK_THAT(light.intensityLm, Catch::Matchers::WithinAbs(markerLumens(LightKind::Ceiling, roomShape(ground, ground.rooms[0]).area), 1e-6));
    CHECK(light.intensityLm >= kMinCeilingLumens);
    CHECK(light.intensityLm <= kMaxCeilingLumens);
    CHECK(light.castShadows);
    CHECK(light.radius >= kMinLightReach);
    CHECK(light.radius <= lightReach(light.intensityLm) + 1e-9);

    const AssemblyComponent& footprint = componentNamed(assembly, "Footprint");
    CHECK(footprint.kind == AssemblyComponentKind::Spline);
    CHECK(footprint.closed);
    CHECK(footprint.points.size() >= 4);
    CHECK(footprint.tags == std::vector<std::string>{"PCG.Footprint"});

    const AssemblyComponent& front = componentNamed(assembly, "FrontDoor");
    CHECK(front.kind == AssemblyComponentKind::Marker);
    CHECK(front.tags == std::vector<std::string>{"PCG.FrontDoor"});
    CHECK_THAT(front.transform.rotationZDegrees, Catch::Matchers::WithinAbs(90.0, 1e-6));

    REQUIRE(assembly.materials.size() == 3);
    CHECK(assembly.materials[0].key == "BrickRed");
    REQUIRE(assembly.textures.size() == 1);
    CHECK(assembly.textures[0].file == "Textures/T_Plaster_BaseColor.png");
    CHECK(assembly.textures[0].hash == std::string(40, 'd'));

    // The file form is valid by the reader and the schema, and every component names a mesh that is listed.
    const Json json = exportAssemblyToJson(assembly);
    INFO(schemaProblem("export-assembly.schema.json", plain(json)));
    REQUIRE(schemaProblem("export-assembly.schema.json", plain(json)).empty());
    const ExportAssemblyRead read = exportAssemblyFromJson(json);
    requireOk(read.status);
    CHECK(read.assembly == assembly);
}

TEST_CASE("two exports of the same building give the same ids, and a hash changes only with its mesh", "[core][assembly]")
{
    TempDir tmp("assembly-stable");
    const Project project = houseProject();
    const ExportAssembly first = makeExportAssembly(houseReport(tmp.path()), nullptr, project);
    const ExportAssembly second = makeExportAssembly(houseReport(tmp.path()), nullptr, project);
    CHECK(first == second);
    CHECK(exportAssemblyToJson(first) == exportAssemblyToJson(second));

    const ExportAssembly changed = makeExportAssembly(houseReport(tmp.path(), std::string(40, 'e')), nullptr, project);
    REQUIRE(changed.meshes.size() == first.meshes.size());
    for (std::size_t i = 0; i < first.meshes.size(); ++i) {
        CHECK(changed.meshes[i].id == first.meshes[i].id);
        if (first.meshes[i].id == "shell_My_Flat_f1") {
            CHECK(changed.meshes[i].hash == std::string(40, 'e'));
        } else {
            CHECK(changed.meshes[i].hash == first.meshes[i].hash);
        }
    }
    CHECK(changed.components == first.components);
    CHECK(changed.materials == first.materials);
}

TEST_CASE("kit pieces are listed, and placed only when the shell no longer holds the walls", "[core][assembly]")
{
    TempDir tmp("assembly-kit");
    ExportReport report = houseReport(tmp.path());
    report.kit.written = true;
    report.kit.file = tmp.path() / "My_Flat_Kit.fbx";
    ModularKit kit;
    KitPiece piece;
    piece.id = "Wall_300x300x20_a1b2c3d4e5f6";
    piece.hash = "a1b2c3d4e5f60708";
    piece.mesh = "SM_Kit_Wall_300x300x20_a1b2c3d4e5f6";
    piece.kind = KitPieceKind::Wall;
    piece.slotNames = {"S0", "S1"};
    CollisionPiece hull;
    piece.collision = {hull};
    kit.pieces = {piece};
    KitPlacement first;
    first.piece = piece.id;
    first.location = {1.0, 2.0, 0.0};
    first.rotationZ = 3.14159265358979323846 / 2.0;
    first.materials = {"brick_red", "plaster"};
    KitPlacement second = first;
    second.location = {4.0, 2.0, 0.0};
    KitPlacement third = first;
    third.location = {7.0, 2.0, 0.0};
    third.materials = {"plaster", "plaster"};
    kit.placements = {first, second, third};

    const ExportAssembly listed = makeExportAssembly(report, &kit, houseProject());
    const AssemblyMesh& mesh = meshWithId(listed, "kit:Wall_300x300x20_a1b2c3d4e5f6");
    CHECK(mesh.role == AssemblyMeshRole::Kit);
    CHECK(mesh.file == "My_Flat_Kit.fbx");
    CHECK(mesh.folder == "Kit/Wall");
    CHECK(mesh.collision == AssemblyCollision::Ucx);
    CHECK(mesh.slotNames == std::vector<std::string>{"S0", "S1"});
    for (const AssemblyComponent& c : listed.components) CHECK(c.name.rfind("Kit_", 0) != 0);

    report.kit.replacesWalls = true;
    const ExportAssembly placed = makeExportAssembly(report, &kit, houseProject());
    const AssemblyComponent& zero = componentNamed(placed, "Kit_Wall_300x300x20_a1b2c3d4e5f6_0");
    CHECK(zero.kind == AssemblyComponentKind::Instanced);
    CHECK(zero.materials == std::vector<std::string>{"BrickRed", "Plaster"});
    REQUIRE(zero.instances.size() == 2);
    CHECK_THAT(zero.instances[0].transform.rotationZDegrees, Catch::Matchers::WithinAbs(90.0, 1e-9));
    const AssemblyComponent& one = componentNamed(placed, "Kit_Wall_300x300x20_a1b2c3d4e5f6_1");
    CHECK(one.materials == std::vector<std::string>{"Plaster", "Plaster"});
    CHECK(one.instances.size() == 1);
    // Placed pieces give their glass to the building's glass mesh, so their hash differs from the listed kit's.
    const AssemblyMesh& placedMesh = meshWithId(placed, "kit:Wall_300x300x20_a1b2c3d4e5f6");
    CHECK(placedMesh.hash.size() == 40);
    CHECK(placedMesh.hash != mesh.hash);

    // A piece the worker joined into the shell's meshes (mergeParts) is still listed, but placed nowhere.
    report.kit.mergedPieces = {piece.id};
    const ExportAssembly merged = makeExportAssembly(report, &kit, houseProject());
    CHECK(meshWithId(merged, "kit:Wall_300x300x20_a1b2c3d4e5f6").hash == placedMesh.hash);
    for (const AssemblyComponent& c : merged.components) CHECK(c.name.rfind("Kit_", 0) != 0);
}

TEST_CASE("a building with its inside apart and an outside only version gives the shell halves, the exterior mesh and the tags the Blueprint reads", "[core][assembly]")
{
    TempDir tmp("assembly-exterior");
    const Project project = houseProject();
    ExportReport report = houseReport(tmp.path());
    for (ExportMeshOutput& mesh : report.fileOutputs[0].meshes) mesh.zone = "outside";
    ExportMeshOutput inside;
    inside.name = "SM_My_Flat_f1_Inside";
    inside.slotCount = 1;
    inside.triangles = 40;
    inside.hash = std::string(40, 'f');
    inside.slotNames = {"Wall_Inside"};
    inside.collision = "none";
    inside.zone = "inside";
    report.fileOutputs[0].meshes.push_back(inside);
    report.exteriorFile = tmp.path() / "My_Flat_Exterior.fbx";
    report.exteriorData = tmp.path() / "My_Flat_exterior.json";
    report.exteriorTriangles = 90;
    Json data = Json{{"format", "plynth-export-exterior"}, {"version", 1}, {"unit", "m"}, {"file", "My_Flat_Exterior.fbx"}, {"back_planes", 2}};
    data["meshes"] = Json::array({Json{{"name", "SM_My_Flat_Exterior"}, {"triangles", 90}, {"hash", std::string(40, 'e')},
                                       {"slot_names", Json::array({"Wall_Outside", "Window_Back"})}, {"translucent", false}, {"collision", "none"}}});
    writeText(report.exteriorData, data.dump(2));
    ExportInteriorSplit split;
    split.insideOpenings = {"o2"};
    report.interiorSplit = split;

    const ExportAssembly assembly = makeExportAssembly(report, nullptr, project);
    CHECK(componentNamed(assembly, "Shell_f1").group == "shell_outside");
    CHECK(componentNamed(assembly, "Shell_f1_Glass").group == "shell_outside");
    CHECK(componentNamed(assembly, "Shell_f1_Inside").group == "shell_inside");
    CHECK(meshWithId(assembly, "shell_My_Flat_f1_Inside").hash == std::string(40, 'f'));

    const AssemblyMesh& mesh = meshWithId(assembly, "exterior_My_Flat_Exterior");
    CHECK(mesh.role == AssemblyMeshRole::Exterior);
    CHECK(mesh.file == "My_Flat_Exterior.fbx");
    CHECK(mesh.asset == "SM_My_Flat_Exterior");
    CHECK(mesh.hash == std::string(40, 'e'));
    CHECK(mesh.collision == AssemblyCollision::None);
    CHECK(mesh.slotNames == std::vector<std::string>{"Wall_Outside", "Window_Back"});
    const AssemblyComponent& exterior = componentNamed(assembly, "Shell_Exterior");
    CHECK(exterior.group == "exterior");
    CHECK(exterior.mesh == mesh.id);
    CHECK(exterior.materials == std::vector<std::string>{"BrickRed", ""});
    CHECK(exterior.tags == std::vector<std::string>{"Plynth.Exterior"});

    const auto has = [](const AssemblyComponent& c, const std::string& tag) { return std::find(c.tags.begin(), c.tags.end(), tag) != c.tags.end(); };
    CHECK(has(componentNamed(assembly, "Door_o2"), "Plynth.Inside"));
    CHECK(has(componentNamed(assembly, "Part_cccccc_0"), "Plynth.Outside"));
    CHECK_FALSE(has(componentNamed(assembly, "Lib_armchair_0"), "Plynth.Outside"));

    const ExportAssemblyRead read = exportAssemblyFromJson(exportAssemblyToJson(assembly));
    REQUIRE(read.status.ok());
    CHECK(read.assembly == assembly);

    // Without the data file or the split an export has no exterior and no halves.
    ExportReport plain = houseReport(tmp.path());
    const ExportAssembly whole = makeExportAssembly(plain, nullptr, project);
    for (const AssemblyComponent& c : whole.components) CHECK(c.group != "exterior");
    CHECK(componentNamed(whole, "Shell_f1").group == "shell");
    CHECK(has(componentNamed(whole, "Door_o2"), "Plynth.Inside") == false);
}

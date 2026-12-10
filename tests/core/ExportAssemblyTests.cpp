#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/ExportAssembly.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <functional>
#include <string>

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
    shell.slots = {"Wall_Outside", "Wall_Inside"};
    shell.collision = AssemblyCollision::Ucx;
    AssemblyMesh kit = shell;
    kit.id = "kit:Wall_300x300x20_a1b2c3d4e5f6";
    kit.role = AssemblyMeshRole::Kit;
    kit.file = "Kit/SM_Kit_Wall_300x300x20_a1b2c3d4e5f6.fbx";
    kit.asset = "SM_Kit_Wall_300x300x20_a1b2c3d4e5f6";
    kit.folder = "Kit/Wall";
    kit.hash = hashOf('b');
    kit.changed = false;
    kit.slots = {"S0", "S1"};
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
    light.castShadows = true;
    light.fixture = "i12";
    light.group = "props";
    light.tags = {"Plynth.Light"};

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

    a.components = {mesh, instanced, door, window, light, spline, marker};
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
                                        AssemblyMeshRole::Library, AssemblyMeshRole::Far}) {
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
    CHECK_FALSE(json["components"][5].contains("group"));
    CHECK(json["budgets"] == Json{{"lights", 32}, {"shadowed_lights", nullptr}});

    const ExportAssemblyRead read = exportAssemblyFromJson(json);
    requireOk(read.status);
    CHECK(read.assembly == assembly);
    CHECK(exportAssemblyToJson(read.assembly) == json);
}

TEST_CASE("an empty assembly and the stub", "[core][assembly]")
{
    Project project = squareProjectWithWalls();
    project.settings.name = "My Flat";
    const ExportAssembly made = makeExportAssembly(ExportReport{}, nullptr, project);
    CHECK(made.building == "My_Flat");
    CHECK(made.meshes.empty());
    CHECK(made.components.empty());
    CHECK(made.tags == std::vector<std::string>{"Plynth.Building"});
    CHECK_FALSE(made.budgets);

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

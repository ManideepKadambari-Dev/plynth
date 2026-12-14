#include "FakeBlender.h"
#include "MaterialCatalogSupport.h"
#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/ExportBudgetReport.h>
#include <plynth/core/ExportMaterials.h>
#include <plynth/core/Exporter.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/QualityTargets.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// A built material with the given channels (0 base colour to 5 occlusion) pointing at some image.
BuiltMaterial built(const std::string& name, const std::string& material, const std::string& surface = "",
                    const std::string& asset = "", std::initializer_list<int> channels = {0, 1, 2, 3})
{
    BuiltMaterial m;
    m.name = name;
    m.material = material;
    m.surface = surface;
    m.asset = asset;
    const auto image = [&](int channel) { return fs::path("D:/Images/" + name + "_" + std::to_string(channel) + ".png"); };
    for (const int channel : channels) {
        switch (channel) {
        case 0: m.baseColor = image(0); break;
        case 1: m.normal = image(1); break;
        case 2: m.roughness = image(2); break;
        case 3: m.metallic = image(3); break;
        case 4: m.opacity = image(4); m.alphaMode = AlphaMode::Blend; break;
        default: m.occlusion = image(5); break;
        }
    }
    return m;
}

// The entry with a key, or null.
const ExportMaterial* materialOf(const ExportMaterialSet& set, const std::string& key)
{
    for (const ExportMaterial& m : set.materials) {
        if (m.key == key) return &m;
    }
    return nullptr;
}

// The entry of a slot, or null.
const ExportSlot* slotOf(const ExportMaterialSet& set, const std::string& slot)
{
    for (const ExportSlot& s : set.slotList) {
        if (s.slot == slot) return &s;
    }
    return nullptr;
}

// A part slot of the plan.
PartSlot wallFace(const std::string& name, const std::string& wall, WallSide side)
{
    PartSlot p;
    p.name = name;
    p.kind = PartKind::WallFace;
    p.object = "f1_Walls";
    p.match.wall = wall;
    p.match.side = side;
    p.floor = "f1";
    p.planId = wall;
    p.label = "Wall " + wall + ", " + (side == WallSide::Left ? "left" : "right") + " side";
    return p;
}

// The materials of a small building: an oak floor under two slots, neutral glass, a sofa's fabric, a light strip.
std::vector<BuiltMaterial> house()
{
    std::vector<BuiltMaterial> list;
    list.push_back(built("Living_Floor", "oak_planks"));
    list.push_back(built("Bedroom_Floor", "oak_planks"));
    list.push_back(built("Glass", "", "Glass", "", {0, 1, 2, 3, 4}));
    list.push_back(built("Fabric.001", "", "", "sofa"));
    BuiltMaterial strip = built("Light_Strip", "");
    strip.emissionColour = std::array<double, 3>{1.0, 0.8, 0.5};
    strip.emissionStrength = 12.5;
    list.push_back(strip);
    return list;
}

const std::vector<std::string> kTextures{"T_OakPlanks_BaseColor.png", "T_OakPlanks_Normal.png", "T_OakPlanks_Roughness.png",
                                         "T_Glass_BaseColor.png",     "T_Glass_Opacity.png",     "T_Sofa_Fabric_BaseColor.jpg"};

// The file form of a set as a plain JSON value, so it can be compared with literals.
nlohmann::json asJson(const ExportMaterialSet& set)
{
    return nlohmann::json::parse(exportMaterialsToJson(set, "My_Flat").dump());
}

// The schema problem of the file form of a set, empty when it is valid.
std::string fileProblem(const ExportMaterialSet& set)
{
    return schemaProblem("export-materials.schema.json", asJson(set));
}

}

TEST_CASE("a material set gives each material one entry whatever slots show it", "[core][export][materials]")
{
    const ExportMaterialSet set = exportMaterialSet(house(), {}, {}, kTextures, "T_", std::nullopt);
    INFO(fileProblem(set));
    CHECK(fileProblem(set).empty());

    std::vector<std::string> keys;
    for (const ExportMaterial& m : set.materials) keys.push_back(m.key);
    CHECK(keys == std::vector<std::string>{"Light_Strip", "Neutral_Glass", "OakPlanks", "Sofa_Fabric"});

    // Two slots of one material share the entry.
    std::vector<std::string> slots;
    for (const ExportSlot& s : set.slotList) slots.push_back(s.slot);
    CHECK(slots == std::vector<std::string>{"Bedroom_Floor", "Glass", "Light_Strip", "Living_Floor", "Sofa_Fabric"});
    REQUIRE(slotOf(set, "Living_Floor"));
    CHECK(slotOf(set, "Living_Floor")->material == "OakPlanks");
    CHECK(slotOf(set, "Bedroom_Floor")->material == "OakPlanks");
    CHECK(slotOf(set, "Living_Floor")->base == "Living_Floor");
    CHECK_FALSE(slotOf(set, "Living_Floor")->part);

    const ExportMaterial* oak = materialOf(set, "OakPlanks");
    REQUIRE(oak);
    CHECK(oak->material == "oak_planks");
    CHECK(oak->asset.empty());
    CHECK(oak->surface.empty());
    CHECK(oak->name == "oak_planks");
    CHECK(oak->materialClass == MaterialClass::Wood);
    CHECK(oak->blend == MaterialBlend::Opaque);
    CHECK_FALSE(oak->twoSided);
    CHECK(oak->textures[0] == "Textures/T_OakPlanks_BaseColor.png");
    CHECK(oak->textures[1] == "Textures/T_OakPlanks_Normal.png");
    CHECK(oak->textures[2] == "Textures/T_OakPlanks_Roughness.png");
    CHECK(oak->textures[3].empty());
    CHECK(oak->textures[4].empty());
    CHECK(oak->settings == MaterialSettings{});
}

TEST_CASE("glass is translucent and two sided, neutral looks and furniture are named from what they are", "[core][export][materials]")
{
    const ExportMaterialSet set = exportMaterialSet(house(), {}, {}, kTextures, "T_", std::nullopt);

    const ExportMaterial* glass = materialOf(set, "Neutral_Glass");
    REQUIRE(glass);
    CHECK(glass->surface == "Glass");
    CHECK(glass->name == "Neutral glass");
    CHECK(glass->materialClass == MaterialClass::Glass);
    CHECK(glass->blend == MaterialBlend::Translucent);
    CHECK(glass->twoSided);
    CHECK(glass->textures[4] == "Textures/T_Glass_Opacity.png");
    CHECK(glass->opacity < 1.0);

    const ExportMaterial* sofa = materialOf(set, "Sofa_Fabric");
    REQUIRE(sofa);
    CHECK(sofa->asset == "sofa");
    CHECK(sofa->material.empty());
    CHECK(sofa->name == "Fabric");
    CHECK(sofa->materialClass == MaterialClass::Fabric);
    CHECK(sofa->textures[0] == "Textures/T_Sofa_Fabric_BaseColor.jpg");
    CHECK(slotOf(set, "Sofa_Fabric")->material == "Sofa_Fabric");
}

TEST_CASE("the light strip has its glow and the class light", "[core][export][materials]")
{
    const ExportMaterialSet set = exportMaterialSet(house(), {}, {}, kTextures, "T_", std::nullopt);
    const ExportMaterial* strip = materialOf(set, "Light_Strip");
    REQUIRE(strip);
    CHECK(strip->materialClass == MaterialClass::Light);
    REQUIRE(strip->settings.emissiveColour);
    CHECK((*strip->settings.emissiveColour) == std::array<double, 3>{1.0, 0.8, 0.5});
    CHECK(strip->settings.emissiveStrength == 12.5);
    CHECK_FALSE(materialOf(set, "OakPlanks")->settings.emissiveColour);

    const nlohmann::json file = asJson(set);
    for (const nlohmann::json& m : file["materials"]) {
        if (m["key"] == "Light_Strip") {
            CHECK(m["settings"]["emissive"] == nlohmann::json{{"colour", {1.0, 0.8, 0.5}}, {"strength", 12.5}});
        } else {
            CHECK(m["settings"]["emissive"].is_null());
        }
    }

    // A glow outside the schema's ranges is held inside them.
    BuiltMaterial wild = built("Light_Strip", "");
    wild.emissionColour = std::array<double, 3>{2.0, -1.0, 0.5};
    wild.emissionStrength = 5000.0;
    const ExportMaterialSet clamped = exportMaterialSet({wild}, {}, {}, {}, "T_", std::nullopt);
    CHECK(fileProblem(clamped).empty());
    CHECK((*clamped.materials[0].settings.emissiveColour) == std::array<double, 3>{1.0, 0.0, 0.5});
    CHECK(clamped.materials[0].settings.emissiveStrength == 1000.0);
}

TEST_CASE("textures are found with the profile's prefix or without one, and a missing file leaves the channel empty", "[core][export][materials]")
{
    const std::vector<std::string> plain{"OakPlanks_BaseColor.png", "oakplanks_normal.png"};
    const ExportMaterialSet set = exportMaterialSet({built("Living_Floor", "oak_planks")}, {}, {}, plain, "", std::nullopt);
    REQUIRE(set.materials.size() == 1);
    CHECK(set.materials[0].textures[0] == "Textures/OakPlanks_BaseColor.png");
    CHECK(set.materials[0].textures[1] == "Textures/oakplanks_normal.png");
    CHECK(set.materials[0].textures[2].empty());

    // The unreal prefix finds nothing among plain names.
    const ExportMaterialSet wrongPrefix = exportMaterialSet({built("Living_Floor", "oak_planks")}, {}, {}, plain, "T_", std::nullopt);
    CHECK(wrongPrefix.materials[0].textures[0].empty());

    // A file name the schema would refuse is never listed.
    const ExportMaterialSet odd = exportMaterialSet({built("Living_Floor", "oak_planks")}, {}, {}, {"T_OakPlanks_BaseColor.png", "bad name.png"},
                                                    "T_", std::nullopt);
    CHECK(odd.materials[0].textures[0] == "Textures/T_OakPlanks_BaseColor.png");
    CHECK(fileProblem(odd).empty());
}

TEST_CASE("an opacity map without glass makes the material masked", "[core][export][materials]")
{
    const ExportMaterialSet set = exportMaterialSet({built("Hedge", "leaves", "", "", {0, 1, 4})}, {}, {}, {"T_Leaves_BaseColor.png", "T_Leaves_Opacity.png"},
                                                    "T_", std::nullopt);
    REQUIRE(set.materials.size() == 1);
    CHECK(set.materials[0].blend == MaterialBlend::Masked);
    CHECK_FALSE(set.materials[0].twoSided);
    CHECK(set.materials[0].textures[4] == "Textures/T_Leaves_Opacity.png");

    // An opacity image the export did not copy leaves the material opaque.
    const ExportMaterialSet none = exportMaterialSet({built("Hedge", "leaves", "", "", {0, 1, 4})}, {}, {}, {"T_Leaves_BaseColor.png"}, "T_", std::nullopt);
    CHECK(none.materials[0].blend == MaterialBlend::Opaque);
}

TEST_CASE("part slots show the material of their base, and one with no base gets a neutral entry", "[core][export][materials]")
{
    const std::vector<UsedPartSlot> used{{"Wall_w1_Left", "Living_Floor", "f1_Walls", "Wall w1, left side"},
                                         {"Wall_w1_Right", "Living_Floor", "f1_Walls", ""},
                                         {"Wall_w9_Left", "Nowhere", "f1_Walls", ""},
                                         {"Wall_w9_Right", "Nowhere", "f1_Walls", ""}};
    const std::vector<PartSlot> info{wallFace("Wall_w1_Left", "w1", WallSide::Left), wallFace("Wall_w9_Right", "w9", WallSide::Right)};
    const ExportMaterialSet set = exportMaterialSet(house(), used, info, kTextures, "T_", std::nullopt);
    INFO(fileProblem(set));
    CHECK(fileProblem(set).empty());

    const ExportSlot* left = slotOf(set, "Wall_w1_Left");
    REQUIRE(left);
    CHECK(left->material == "OakPlanks");
    CHECK(left->base == "Living_Floor");
    REQUIRE(left->part);
    CHECK(left->part->kind == PartKind::WallFace);
    CHECK(left->part->planId == "w1");
    CHECK(slotOf(set, "Wall_w1_Right")->material == "OakPlanks");
    CHECK_FALSE(slotOf(set, "Wall_w1_Right")->part);

    // The base the build never made: both part slots share one entry of class other.
    CHECK(slotOf(set, "Wall_w9_Left")->material == "Nowhere");
    CHECK(slotOf(set, "Wall_w9_Right")->material == "Nowhere");
    CHECK(slotOf(set, "Wall_w9_Right")->part);
    const ExportMaterial* neutral = materialOf(set, "Nowhere");
    REQUIRE(neutral);
    CHECK(neutral->materialClass == MaterialClass::Other);
    CHECK(neutral->blend == MaterialBlend::Opaque);
    CHECK(neutral->textures == std::array<std::string, 6>{});
    CHECK(set.materials.size() == 5);

    // Sorted by slot.
    CHECK(std::is_sorted(set.slotList.begin(), set.slotList.end(), [](const ExportSlot& a, const ExportSlot& b) { return a.slot < b.slot; }));
    CHECK(std::is_sorted(set.materials.begin(), set.materials.end(), [](const ExportMaterial& a, const ExportMaterial& b) { return a.key < b.key; }));
}

TEST_CASE("the glass slot of a window is listed when only its frame is reported", "[core][export][materials]")
{
    const auto fill = [](const std::string& name, const std::string& slot, const std::string& opening) {
        PartSlot p;
        p.name = name;
        p.kind = PartKind::Fill;
        p.object = "f1_" + opening + "_Window";
        p.match.slot = slot;
        p.floor = "f1";
        p.planId = opening;
        p.label = slot + " of window " + opening;
        return p;
    };
    // The sash holds Glass_o2 but the worker reports only the frame; o3 reports nothing, so it stays out.
    const std::vector<PartSlot> info{fill("Frame_o2", "Frame", "o2"), fill("Glass_o2", "Glass", "o2"), fill("Frame_o3", "Frame", "o3"),
                                     fill("Glass_o3", "Glass", "o3")};
    const std::vector<UsedPartSlot> used{{"Frame_o2", "Frame", "f1_o2_Window", ""}};
    const ExportMaterialSet set = exportMaterialSet(house(), used, info, kTextures, "T_", std::nullopt);
    INFO(fileProblem(set));
    CHECK(fileProblem(set).empty());

    const ExportSlot* glass = slotOf(set, "Glass_o2");
    REQUIRE(glass);
    CHECK(glass->base == "Glass");
    CHECK(glass->material == slotOf(set, "Glass")->material);
    REQUIRE(glass->part);
    CHECK(glass->part->kind == PartKind::Fill);
    CHECK(slotOf(set, "Frame_o2"));
    CHECK_FALSE(slotOf(set, "Frame_o3"));
    CHECK_FALSE(slotOf(set, "Glass_o3"));

    const Json json = exportMaterialsToJson(set, "b");
    CHECK(std::any_of(json["slots"].begin(), json["slots"].end(), [](const Json& s) { return s["slot"] == "Glass_o2" && s["base"] == "Glass"; }));
}

TEST_CASE("the same inputs always give the same set and a repeated slot is listed once", "[core][export][materials]")
{
    std::vector<BuiltMaterial> list = house();
    list.push_back(built("Living_Floor", "oak_planks"));
    const std::vector<UsedPartSlot> used{{"Wall_w1_Left", "Living_Floor", "f1_Walls", ""}, {"Wall_w1_Left", "Glass", "f1_Walls", ""}};
    const ExportMaterialSet first = exportMaterialSet(list, used, {}, kTextures, "T_", std::nullopt);
    const ExportMaterialSet second = exportMaterialSet(list, used, {}, kTextures, "T_", std::nullopt);
    CHECK(first == second);
    CHECK(std::count_if(first.slotList.begin(), first.slotList.end(), [](const ExportSlot& s) { return s.slot == "Living_Floor"; }) == 1);
    CHECK(slotOf(first, "Wall_w1_Left")->base == "Living_Floor");
}

TEST_CASE("classes and tile sizes come from the library when it has the material", "[core][export][materials]")
{
    MaterialTestLibrary lib("export-materials-library");
    MaterialInfo info = makeMaterialOnDisk(lib.paths, "oak_planks", "Oak planks");
    info.materialClass = MaterialClass::Metal; // a class the words would never guess
    info.tileSize = {2.0, 0.5};
    requireOk(lib.catalog->indexMaterial(info));
    lib.catalog.reset();

    const ExportMaterialSet set = exportMaterialSet({built("Living_Floor", "oak_planks"), built("Walls", "unknown_stone")}, {}, {}, {}, "T_", lib.paths);
    const ExportMaterial* oak = materialOf(set, "OakPlanks");
    REQUIRE(oak);
    CHECK(oak->materialClass == MaterialClass::Metal);
    CHECK(oak->name == "Oak planks");
    CHECK(oak->settings.worldTileSize == std::array<double, 2>{2.0, 0.5});

    // A material the library does not have is guessed from its id.
    const ExportMaterial* stone = materialOf(set, "UnknownStone");
    REQUIRE(stone);
    CHECK(stone->materialClass == MaterialClass::Stone);
    CHECK(stone->name == "unknown_stone");
    CHECK(stone->settings.worldTileSize == std::array<double, 2>{1.0, 1.0});

    // The size the build used wins over the library's.
    BuiltMaterial sized = built("Living_Floor", "oak_planks");
    sized.tileSize = TileSize{3.0, 4.0};
    const ExportMaterialSet withBuilt = exportMaterialSet({sized}, {}, {}, {}, "T_", lib.paths);
    CHECK(withBuilt.materials[0].settings.worldTileSize == std::array<double, 2>{3.0, 4.0});
    CHECK(fileProblem(withBuilt).empty());
}

TEST_CASE("the materials file is valid for an empty set and lists only the classes it uses in their order", "[core][export][materials]")
{
    const ExportMaterialSet empty;
    CHECK(fileProblem(empty).empty());
    const nlohmann::json none = asJson(empty);
    CHECK(none["format"] == "plynth-export-materials");
    CHECK(none["version"] == 1);
    CHECK(none["building"] == "My_Flat");
    CHECK(none["classes"].empty());
    CHECK(none["materials"].empty());
    CHECK(none["slots"].empty());

    const ExportMaterialSet set = exportMaterialSet(house(), {{"Wall_w1_Left", "Living_Floor", "f1_Walls", ""}},
                                                    {wallFace("Wall_w1_Left", "w1", WallSide::Left)}, kTextures, "T_", std::nullopt);
    const nlohmann::json file = asJson(set);
    std::vector<std::string> classes;
    for (const nlohmann::json& c : file["classes"]) classes.push_back(c["id"].get<std::string>());
    CHECK(classes == std::vector<std::string>{"wood", "glass", "fabric", "light"});
    CHECK(file["classes"][0]["name"] == "Wood");

    const nlohmann::json glass = [&]() {
        for (const nlohmann::json& m : file["materials"]) {
            if (m["key"] == "Neutral_Glass") return m;
        }
        return nlohmann::json(nullptr);
    }();
    REQUIRE(glass.is_object());
    CHECK(glass["material"].is_null());
    CHECK(glass["asset"].is_null());
    CHECK(glass["surface"] == "Glass");
    CHECK(glass["class"] == "glass");
    CHECK(glass["blend"] == "translucent");
    CHECK(glass["two_sided"] == true);
    CHECK(glass["textures"]["base_color"] == "Textures/T_Glass_BaseColor.png");
    CHECK(glass["textures"]["normal"].is_null());
    CHECK(glass["settings"]["mapping"] == "uv");
    CHECK(glass["settings"]["tiling"] == nlohmann::json::array({1.0, 1.0}));
    CHECK(glass["settings"]["world_tile_size"] == nlohmann::json::array({1.0, 1.0}));

    for (const nlohmann::json& slot : file["slots"]) {
        if (slot["slot"] == "Wall_w1_Left") {
            CHECK(slot["part"]["kind"] == "wall_face");
            CHECK(slot["part"]["side"] == "left");
            CHECK(slot["part"]["floor"] == "f1");
            CHECK(slot["part"]["plan_id"] == "w1");
            CHECK(slot["part"]["object"] == "f1_Walls");
        } else {
            CHECK(slot["part"].is_null());
        }
    }
}

TEST_CASE("the mapping and blend names read back", "[core][export][materials]")
{
    CHECK(materialMappingName(MaterialMapping::Uv) == "uv");
    CHECK(materialMappingName(MaterialMapping::World) == "world");
    CHECK(materialMappingFromName("world") == MaterialMapping::World);
    CHECK(materialMappingFromName("uv") == MaterialMapping::Uv);
    CHECK_FALSE(materialMappingFromName("planar"));
    CHECK(materialBlendName(MaterialBlend::Opaque) == "opaque");
    CHECK(materialBlendName(MaterialBlend::Masked) == "masked");
    CHECK(materialBlendName(MaterialBlend::Translucent) == "translucent");
}

namespace {

// A project folder with a stand in building.blend, a hand written build/materials.json and a fake Blender.
struct MaterialsExportFixture {
    explicit MaterialsExportFixture(const std::string& tag, const std::string& mode = "") : tmp(tag)
    {
        projectFolder = tmp.path() / "Project";
        fs::create_directories(projectFolder / "build");
        std::ofstream(projectFolder / "build" / "building.blend", std::ios::binary) << "FAKEBLEND";
        fs::copy_file(fs::path(PLYNTH_TEST_DATA_DIR) / "export" / "materials.json", projectFolder / "build" / "materials.json",
                      fs::copy_options::overwrite_existing);
        blenderFolder = tmp.path() / "blender";
        request.projectFolder = projectFolder;
        request.reuse = false;
        request.project = squareProjectWithWalls();
        request.project.settings.name = "Square";
        request.blender = inspectBlender(makeFakeBlender(blenderFolder, "5.2.0", mode));
        request.run.scriptsFolder = makeFakeScripts(tmp.path() / "scripts");
    }

    fs::path exportDir() const { return projectFolder / "export"; }

    TempDir tmp;
    fs::path projectFolder;
    fs::path blenderFolder;
    ExportRequest request;
};

}

TEST_CASE("a plain export writes the materials file and names it in the report", "[core][export][materials][run]")
{
    MaterialsExportFixture f("materials-plain");
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    REQUIRE(report.exported);
    CHECK(report.materialsFile == f.exportDir() / "Square_materials.json");
    REQUIRE(fs::is_regular_file(report.materialsFile));

    const nlohmann::json file = nlohmann::json::parse(readTextFile(report.materialsFile));
    INFO(schemaProblem("export-materials.schema.json", file));
    CHECK(schemaProblem("export-materials.schema.json", file).empty());
    CHECK(file["building"] == "Square");

    std::vector<std::string> keys;
    for (const nlohmann::json& m : file["materials"]) keys.push_back(m["key"].get<std::string>());
    CHECK(keys == std::vector<std::string>{"Neutral_Glass", "OakPlanks", "Sofa_Fabric"});
    for (const nlohmann::json& m : file["materials"]) {
        if (m["key"] == "Neutral_Glass") {
            CHECK(m["class"] == "glass");
            CHECK(m["blend"] == "translucent");
            // The fake worker only copied T_Fake_BaseColor.png, so the plain profile finds no texture.
            CHECK(m["textures"]["base_color"].is_null());
        }
        if (m["key"] == "OakPlanks") CHECK(m["class"] == "wood");
    }

    const ExportReportRead read = readExportReport(f.projectFolder);
    requireOk(read.status);
    CHECK(read.report.materialsFile == report.materialsFile);

}

TEST_CASE("a blocked export keeps the last materials file and the report keeps naming it", "[core][export][materials][run]")
{
    MaterialsExportFixture blocked("materials-blocked", "quality_fail");
    blocked.request.settings.force = true;
    requireOk(runExport(blocked.request).status);
    REQUIRE(fs::is_regular_file(blocked.exportDir() / "Square_materials.json"));
    std::ofstream(blocked.exportDir() / "Square_materials.json", std::ios::binary | std::ios::trunc) << "{\"mark\": 1}";
    blocked.request.settings.force = false;
    const ExportReport stopped = runExport(blocked.request);
    CHECK(stopped.status.code == ErrorCode::QualityFailed);
    CHECK_FALSE(stopped.exported);
    CHECK(stopped.materialsFile == blocked.exportDir() / "Square_materials.json");
    CHECK(readTextFile(blocked.exportDir() / "Square_materials.json") == "{\"mark\": 1}");
}

TEST_CASE("a checks only export writes no materials file", "[core][export][materials][run]")
{
    MaterialsExportFixture f("materials-checks-only");
    f.request.settings.write = false;
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    CHECK(report.materialsFile.empty());
    CHECK_FALSE(fs::exists(f.exportDir() / "Square_materials.json"));
}

TEST_CASE("the unreal profile writes the materials file into its own folder with the prefixed texture names", "[core][export][materials][run]")
{
    MaterialsExportFixture f("materials-unreal");
    f.request.settings.profile = ExportProfile::Unreal;
    f.request.outputFolder = f.tmp.path() / "out";
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    REQUIRE(report.exported);
    CHECK(report.materialsFile == f.tmp.path() / "out" / "Square_materials.json");
    CHECK_FALSE(fs::exists(f.exportDir() / "Square_materials.json"));

    const nlohmann::json file = nlohmann::json::parse(readTextFile(report.materialsFile));
    CHECK(schemaProblem("export-materials.schema.json", file).empty());
    CHECK(file["materials"].size() == 3);
}

TEST_CASE("a rename removes the materials file of the old name", "[core][export][materials][run]")
{
    MaterialsExportFixture f("materials-rename");
    requireOk(runExport(f.request).status);
    REQUIRE(fs::exists(f.exportDir() / "Square_materials.json"));
    f.request.project.settings.name = "Other";
    requireOk(runExport(f.request).status);
    CHECK(fs::exists(f.exportDir() / "Other_materials.json"));
    CHECK_FALSE(fs::exists(f.exportDir() / "Square_materials.json"));
}

TEST_CASE("the built materials file reads the glow of the light strip", "[core][export][materials]")
{
    TempDir tmp("built-emission");
    const fs::path folder = tmp.path() / "Project";
    fs::create_directories(folder / "build");
    const auto write = [&](const nlohmann::json& emission) {
        nlohmann::json file = nlohmann::json::parse(readTextFile(fs::path(PLYNTH_TEST_DATA_DIR) / "export" / "materials.json"));
        file["materials"][0]["emission"] = emission;
        std::ofstream(folder / "build" / "materials.json", std::ios::binary | std::ios::trunc) << file.dump(2);
        return file;
    };

    const nlohmann::json good = write({{"colour", {1.0, 0.75, 0.5}}, {"strength", 8.0}});
    INFO(schemaProblem("build-materials.schema.json", good));
    CHECK(schemaProblem("build-materials.schema.json", good).empty());
    const BuiltMaterialsRead read = readBuiltMaterials(folder);
    requireOk(read.status);
    REQUIRE(read.materials.size() == 3);
    REQUIRE(read.materials[0].emissionColour);
    CHECK((*read.materials[0].emissionColour) == std::array<double, 3>{1.0, 0.75, 0.5});
    CHECK(read.materials[0].emissionStrength == 8.0);
    CHECK_FALSE(read.materials[1].emissionColour);
    CHECK(read.materials[1].emissionStrength == 0.0);

    // An older file with no emission reads with none.
    std::ofstream(folder / "build" / "materials.json", std::ios::binary | std::ios::trunc)
        << readTextFile(fs::path(PLYNTH_TEST_DATA_DIR) / "export" / "materials.json");
    const BuiltMaterialsRead old = readBuiltMaterials(folder);
    requireOk(old.status);
    for (const BuiltMaterial& m : old.materials) CHECK_FALSE(m.emissionColour);

    // A glow with the wrong shape is refused.
    for (const nlohmann::json& bad : {nlohmann::json{{"colour", {1.0, 0.5}}, {"strength", 1.0}},
                                      nlohmann::json{{"colour", {1.0, 0.5, "x"}}, {"strength", 1.0}},
                                      nlohmann::json{{"colour", {1.0, 0.5, 0.5}}, {"strength", -1.0}},
                                      nlohmann::json{{"colour", {1.0, 0.5, 0.5}}},
                                      nlohmann::json("glow")}) {
        write(bad);
        INFO(bad.dump());
        CHECK(readBuiltMaterials(folder).status.code == ErrorCode::BadFile);
    }
}

TEST_CASE("an ORM texture fills ormTexture and empties the three maps", "[core][export][materials][budget]")
{
    std::vector<std::string> textures{"T_OakPlanks_BaseColor.png", "T_OakPlanks_Normal.png", "T_OakPlanks_ORM.png",
                                      "T_OakPlanks_Roughness.png"};
    const ExportMaterialSet set = exportMaterialSet(house(), {}, {}, textures, "T_", std::nullopt);
    const ExportMaterial* oak = materialOf(set, "OakPlanks");
    REQUIRE(oak);
    CHECK(oak->ormTexture == "Textures/T_OakPlanks_ORM.png");
    CHECK(oak->textures[0] == "Textures/T_OakPlanks_BaseColor.png");
    CHECK(oak->textures[1] == "Textures/T_OakPlanks_Normal.png");
    CHECK(oak->textures[2].empty());
    CHECK(oak->textures[3].empty());
    CHECK(oak->textures[5].empty());

    const ExportMaterial* glass = materialOf(set, "Neutral_Glass");
    REQUIRE(glass);
    CHECK(glass->ormTexture.empty());

    INFO(fileProblem(set));
    CHECK(fileProblem(set).empty());
    const nlohmann::json file = asJson(set);
    bool found = false;
    for (const nlohmann::json& m : file["materials"]) {
        if (m["key"] == "OakPlanks") {
            found = true;
            CHECK(m["textures"]["orm"] == "Textures/T_OakPlanks_ORM.png");
            CHECK(m["textures"]["roughness"].is_null());
        } else {
            CHECK(m["textures"]["orm"].is_null());
        }
    }
    CHECK(found);

    // Without the packed image the separate maps stay, and the plain prefix finds an ORM image too.
    const ExportMaterialSet separate = exportMaterialSet(house(), {}, {}, kTextures, "T_", std::nullopt);
    CHECK(materialOf(separate, "OakPlanks")->ormTexture.empty());
    CHECK(materialOf(separate, "OakPlanks")->textures[2] == "Textures/T_OakPlanks_Roughness.png");
    const ExportMaterialSet plainNames = exportMaterialSet(house(), {}, {}, {"OakPlanks_ORM.png"}, "", std::nullopt);
    CHECK(materialOf(plainNames, "OakPlanks")->ormTexture == "Textures/OakPlanks_ORM.png");

    // A part slot of the same material shares the entry and its packed image.
    PartSlot part;
    part.name = "Wall_w1_Left";
    UsedPartSlot used{"Wall_w1_Left", "Living_Floor", "f1_Walls", {}};
    const ExportMaterialSet withPart = exportMaterialSet(house(), {used}, {part}, textures, "T_", std::nullopt);
    CHECK(materialOf(withPart, "OakPlanks")->ormTexture == "Textures/T_OakPlanks_ORM.png");
}

namespace {

// The params of the job the last export sent to the fake Blender.
nlohmann::json sentParams(const MaterialsExportFixture& f)
{
    return nlohmann::json::parse(readTextFile(f.projectFolder / "build" / "export_work" / "job.json"))["params"];
}

}

TEST_CASE("the job names the translucent slots and takes the texture budget from the project", "[core][export][budget][run]")
{
    MaterialsExportFixture f("budget-job");
    f.request.project.settings.budget.textureSize = 512;
    f.request.project.settings.budget.smallItemTextureSize = 256;
    requireOk(runExport(f.request).status);
    const nlohmann::json params = sentParams(f);
    CHECK(params["shaping"]["translucent_slots"] == nlohmann::json::array({"Glass"}));
    CHECK(params["shaping"]["remove_hidden_faces"] == true);
    CHECK(params["shaping"]["instances"] == false);
    CHECK(params["shaping"]["instances_file"].is_null());
    CHECK(params["texture_budget"]["max_size"] == 512);
    CHECK(params["texture_budget"]["small_item_max_size"] == 256);
    CHECK(schemaProblem("blender-job.schema.json", nlohmann::json::parse(readTextFile(f.projectFolder / "build" / "export_work" / "job.json"))).empty());
}

TEST_CASE("an export measures itself against the budget and the report keeps it", "[core][export][budget][run]")
{
    MaterialsExportFixture f("budget-report");
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    REQUIRE(report.exported);
    CHECK(report.budget.materials == 2);
    CHECK(report.budget.furnitureMaterials == 1);
    CHECK(report.budget.slotCount == 2);
    CHECK(report.budget.textures.size() == 1);
    CHECK(report.budget.textures[0].width == 2048);
    CHECK(report.budget.drawnTriangles == 144);
    CHECK(report.budget.hiddenFacesRemoved == 5);
    CHECK(report.budget.items.size() == 1);
    CHECK(report.budget.items[0].name == "sofa");
    CHECK(report.instancesFile.empty());
    CHECK(report.instancesData.empty());
    REQUIRE_FALSE(report.checks.empty());
    CHECK(report.checks.back().id == "budget");
    CHECK(report.checks.back().status == QualityStatus::Pass);

    const nlohmann::json written = nlohmann::json::parse(readTextFile(report.reportFile));
    INFO(schemaProblem("export-report.schema.json", written));
    CHECK(schemaProblem("export-report.schema.json", written).empty());
    CHECK(written["budget"]["materials"] == 2);
    CHECK(written["instances_file"].is_null());

    const ExportReportRead read = readExportReport(f.projectFolder);
    requireOk(read.status);
    CHECK(read.report.budget == report.budget);

    // A report from before the budget reads, with an empty budget.
    nlohmann::json old = written;
    old.erase("budget");
    old.erase("instances_file");
    old.erase("instances_data");
    std::ofstream(report.reportFile, std::ios::binary | std::ios::trunc) << old.dump(2);
    const ExportReportRead older = readExportReport(f.projectFolder);
    requireOk(older.status);
    CHECK(older.report.budget == ExportBudgetReport{});
    CHECK(older.report.instancesFile.empty());

    // A budget of the wrong type is a bad report.
    nlohmann::json bad = written;
    bad["budget"]["slots"] = "many";
    std::ofstream(report.reportFile, std::ios::binary | std::ios::trunc) << bad.dump(2);
    CHECK(readExportReport(f.projectFolder).status.code == ErrorCode::BadFile);
}

TEST_CASE("the budget only warns: an export over it is still written", "[core][export][budget][run]")
{
    MaterialsExportFixture f("budget-warn");
    f.request.project.settings.budget.textureSize = 128;
    f.request.project.settings.budget.smallItemTextureSize = 128;
    f.request.project.settings.budget.materials = 1;
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    REQUIRE(report.exported);
    CHECK(report.passed());
    CHECK(report.warningCount() == 1);
    const QualityCheckResult& check = report.checks.back();
    CHECK(check.id == "budget");
    CHECK(check.status == QualityStatus::Warning);
    CHECK(check.findings.size() == 2);
    CHECK(report.budget.budget.textureSize == 128);
}

TEST_CASE("instances are written, moved with the group files and removed by the next export", "[core][export][budget][run]")
{
    MaterialsExportFixture f("budget-instances");
    f.request.settings.shaping.instances = true;
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    REQUIRE(report.exported);
    CHECK(report.instancesFile == f.exportDir() / "Square_Instances.fbx");
    CHECK(report.instancesData == f.exportDir() / "Square_instances.json");
    REQUIRE(fs::is_regular_file(report.instancesFile));
    REQUIRE(fs::is_regular_file(report.instancesData));
    CHECK(sentParams(f)["shaping"]["instances_file"] == "Square_Instances.fbx");
    CHECK_FALSE(fs::exists(f.exportDir() / ".staging"));

    const nlohmann::json data = nlohmann::json::parse(readTextFile(report.instancesData));
    INFO(schemaProblem("export-instances.schema.json", data));
    CHECK(schemaProblem("export-instances.schema.json", data).empty());
    CHECK(data["building"] == "Square");
    CHECK(data["file"] == "Square_Instances.fbx");
    REQUIRE(data["meshes"].size() == 1);
    CHECK(data["meshes"][0]["mesh"] == "SM_FakeChair");
    CHECK(data["meshes"][0]["placements"][0]["id"] == "i1");
    CHECK(data["meshes"][0]["placements"][1]["id"] == "i2");
    CHECK(report.budget.instanceMeshes == 1);
    CHECK(report.budget.placements == 2);
    CHECK(report.budget.drawnTriangles == 144 + 2 * 300);
    CHECK(report.budget.uniqueTriangles == 144 + 300);

    const nlohmann::json written = nlohmann::json::parse(readTextFile(report.reportFile));
    CHECK(schemaProblem("export-report.schema.json", written).empty());
    CHECK(written["instances_file"] == pathToUtf8(report.instancesFile));
    CHECK(readExportReport(f.projectFolder).report.instancesData == report.instancesData);

    // A blocked export leaves them, a later one without instances removes them.
    f.request.settings.shaping.instances = false;
    const ExportReport again = runExport(f.request);
    requireOk(again.status);
    CHECK(again.instancesFile.empty());
    CHECK_FALSE(fs::exists(f.exportDir() / "Square_Instances.fbx"));
    CHECK_FALSE(fs::exists(f.exportDir() / "Square_instances.json"));
}

TEST_CASE("the outside only version is written, moved with the group files, reported and removed by the next export", "[core][export][zones][run]")
{
    MaterialsExportFixture f("exterior-only");
    f.request.settings.shaping.exteriorOnly = true;
    f.request.settings.shaping.splitInterior = true;
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    REQUIRE(report.exported);
    CHECK(report.exteriorFile == f.exportDir() / "Square_Exterior.fbx");
    CHECK(report.exteriorData == f.exportDir() / "Square_exterior.json");
    REQUIRE(fs::is_regular_file(report.exteriorFile));
    REQUIRE(fs::is_regular_file(report.exteriorData));
    CHECK(report.exteriorTriangles == 90);
    CHECK(report.exteriorBackPlanes == 3);
    REQUIRE(report.interiorSplit.has_value());
    CHECK(report.interiorSplit->insideOpenings == std::vector<std::string>{"o2"});
    CHECK(report.interiorSplit->splitObjects == 2);
    REQUIRE_FALSE(report.fileOutputs.empty());
    CHECK(report.fileOutputs[0].meshes[0].zone == "outside");
    CHECK(sentParams(f)["shaping"]["exterior_only"] == true);
    CHECK(sentParams(f)["shaping"]["split_interior"] == true);
    CHECK_FALSE(fs::exists(f.exportDir() / ".staging"));

    const nlohmann::json written = nlohmann::json::parse(readTextFile(report.reportFile));
    INFO(schemaProblem("export-report.schema.json", written));
    CHECK(schemaProblem("export-report.schema.json", written).empty());
    CHECK(written["exterior"]["file"] == pathToUtf8(report.exteriorFile));
    CHECK(written["exterior"]["back_planes"] == 3);
    CHECK(written["interior_split"]["split_objects"] == 2);
    CHECK(written["outputs"]["files"][0]["meshes"][0]["zone"] == "outside");
    const ExportReport read = readExportReport(f.projectFolder).report;
    CHECK(read.exteriorFile == report.exteriorFile);
    CHECK(read.exteriorData == report.exteriorData);
    CHECK(read.exteriorTriangles == 90);
    REQUIRE(read.interiorSplit.has_value());
    CHECK(read.interiorSplit->insideOpenings == report.interiorSplit->insideOpenings);
    CHECK(read.fileOutputs[0].meshes[0].zone == "outside");

    // An export without either switch sends neither key and removes the files of the one before.
    f.request.settings.shaping.exteriorOnly = false;
    f.request.settings.shaping.splitInterior = false;
    const ExportReport again = runExport(f.request);
    requireOk(again.status);
    CHECK(again.exteriorFile.empty());
    CHECK_FALSE(again.interiorSplit.has_value());
    CHECK_FALSE(fs::exists(f.exportDir() / "Square_Exterior.fbx"));
    CHECK_FALSE(fs::exists(f.exportDir() / "Square_exterior.json"));
    CHECK_FALSE(sentParams(f)["shaping"].contains("exterior_only"));
    CHECK_FALSE(sentParams(f)["shaping"].contains("split_interior"));
}

TEST_CASE("a project without a quality target sends full size caps and no target switches", "[core][export][quality][run]")
{
    MaterialsExportFixture f("quality-full");
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    const nlohmann::json params = sentParams(f);
    CHECK(params["texture_budget"]["max_size"].is_null());
    CHECK(params["texture_budget"]["small_item_max_size"].is_null());
    for (const char* key : {"nanite", "lod_count", "collision", "extras"}) CHECK_FALSE(params["shaping"].contains(key));
    CHECK(params["shaping"]["pack_orm"] == false);
    CHECK(report.budget.target == "full");
    const nlohmann::json written = nlohmann::json::parse(readTextFile(report.reportFile));
    CHECK_FALSE(written["budget"].contains("target"));
    CHECK_FALSE(written["budget"].contains("reduced"));
    CHECK(written["budget"]["limits"]["texture_size"].is_null());
    CHECK(schemaProblem("export-report.schema.json", written).empty());
}

TEST_CASE("the mobile target sends its caps and switches and the report names it", "[core][export][quality][orm][run]")
{
    MaterialsExportFixture f("quality-mobile");
    SetQualityTargetCommand pick("mobile");
    requireOk(pick.apply(f.request.project));
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    const nlohmann::json params = sentParams(f);
    CHECK(params["texture_budget"]["max_size"] == 1024);
    CHECK(params["texture_budget"]["small_item_max_size"] == 512);
    CHECK(params["shaping"]["nanite"] == false);
    CHECK_FALSE(params["shaping"].contains("lod_count"));
    CHECK_FALSE(params["shaping"].contains("collision"));
    CHECK(params["shaping"]["pack_orm"] == true);
    CHECK(schemaProblem("blender-job.schema.json", nlohmann::json::parse(readTextFile(f.projectFolder / "build" / "export_work" / "job.json"))).empty());
    CHECK(report.budget.target == "mobile");
    CHECK(report.budget.budget.textureSize == 1024);
    const nlohmann::json written = nlohmann::json::parse(readTextFile(report.reportFile));
    CHECK(written["budget"]["target"] == "mobile");
    CHECK(schemaProblem("export-report.schema.json", written).empty());
    const ExportReportRead read = readExportReport(f.projectFolder);
    requireOk(read.status);
    CHECK(read.report.budget.target == "mobile");
}

TEST_CASE("pack ORM can be asked for one plain export without a target", "[core][export][orm][run]")
{
    MaterialsExportFixture f("quality-pack");
    f.request.settings.shaping.packOrm = true;
    requireOk(runExport(f.request).status);
    CHECK(sentParams(f)["shaping"]["pack_orm"] == true);
    CHECK_FALSE(sentParams(f)["shaping"].contains("nanite"));
}

TEST_CASE("tiling breakup goes on opaque building surfaces only and the default look changes nothing", "[core][export][materials][look]")
{
    const ExportMaterialSet plain = exportMaterialSet(house(), {}, {}, kTextures, "T_", std::nullopt);
    ExportMaterialSet same = plain;
    applyLookSettings(same, LookSettings{});
    CHECK(same == plain);
    CHECK(asJson(same).dump() == asJson(plain).dump());
    CHECK_FALSE(asJson(same).contains("weathering"));

    LookSettings look;
    look.tilingBreakup = true;
    ExportMaterialSet broken = plain;
    applyLookSettings(broken, look);
    REQUIRE(materialOf(broken, "OakPlanks"));
    REQUIRE(materialOf(broken, "OakPlanks")->settings.breakup);
    CHECK(*materialOf(broken, "OakPlanks")->settings.breakup == MaterialBreakup{});
    CHECK_FALSE(materialOf(broken, "Neutral_Glass")->settings.breakup);
    CHECK_FALSE(materialOf(broken, "Sofa_Fabric")->settings.breakup);
    CHECK_FALSE(materialOf(broken, "Light_Strip")->settings.breakup);
    CHECK_FALSE(broken.weathering);
    INFO(fileProblem(broken));
    CHECK(fileProblem(broken).empty());
    const nlohmann::json file = asJson(broken);
    for (const nlohmann::json& m : file["materials"]) {
        INFO(m["key"].get<std::string>());
        CHECK(m["settings"].contains("breakup") == (m["key"] == "OakPlanks"));
    }

    applyLookSettings(broken, LookSettings{});
    CHECK(broken == plain);
}

TEST_CASE("the materials file carries the project's weathering for the engine parents", "[core][export][materials][look]")
{
    ExportMaterialSet set = exportMaterialSet(house(), {}, {}, kTextures, "T_", std::nullopt);
    LookSettings look;
    Weathering w;
    w.amount = 0.8;
    w.dirtHeight = 1.0;
    w.edgeWear = false;
    w.seed = 42;
    look.weathering = w;
    applyLookSettings(set, look);
    REQUIRE(set.weathering);
    CHECK(*set.weathering == w);
    INFO(fileProblem(set));
    CHECK(fileProblem(set).empty());
    const nlohmann::json file = asJson(set);
    CHECK(file["weathering"]["amount"] == 0.8);
    CHECK(file["weathering"]["dirt_height"] == 1.0);
    CHECK(file["weathering"]["streaks"] == true);
    CHECK(file["weathering"]["edge_wear"] == false);
    CHECK(file["weathering"]["seed"] == 42);
    for (const nlohmann::json& m : file["materials"]) CHECK_FALSE(m["settings"].contains("breakup"));
}

TEST_CASE("an export with tiling breakup and weathering writes them into the materials file", "[core][export][materials][look][run]")
{
    MaterialsExportFixture f("materials-look");
    f.request.project.settings.look.tilingBreakup = true;
    f.request.project.settings.look.weathering = Weathering{};
    const ExportReport report = runExport(f.request);
    requireOk(report.status);
    REQUIRE(fs::is_regular_file(report.materialsFile));
    const nlohmann::json file = nlohmann::json::parse(readTextFile(report.materialsFile));
    INFO(schemaProblem("export-materials.schema.json", file));
    CHECK(schemaProblem("export-materials.schema.json", file).empty());
    REQUIRE(file.contains("weathering"));
    CHECK(file["weathering"]["seed"] == 1);
    for (const nlohmann::json& m : file["materials"]) {
        INFO(m["key"].get<std::string>());
        CHECK(m["settings"].contains("breakup") == (m["key"] == "OakPlanks"));
    }
}

TEST_CASE("extra channels get their textures, numbers and glow, and a material without them is unchanged", "[core][export][materials][exportmaterials]")
{
    BuiltMaterial lamp = built("Shade", "", "", "lamp", {0, 1, 2, 3});
    lamp.extraMaps[MapChannel::Emission] = fs::path("D:/Images/lamp_emission.png");
    lamp.extraMaps[MapChannel::CoatNormal] = fs::path("D:/Images/lamp_coat_normal.png");
    lamp.surfaceValues.emissionStrength = 5.0;
    lamp.emissionColour = std::array<double, 3>{1.0, 1.0, 1.0};
    lamp.emissionStrength = 5.0;
    const std::vector<std::string> files{"T_Lamp_Shade_BaseColor.png", "T_Lamp_Shade_Emission.png", "T_Lamp_Shade_CoatNormal.png"};
    const ExportMaterialSet set = exportMaterialSet({lamp, built("Living_Floor", "oak_planks")}, {}, {},
                                                    {"T_OakPlanks_BaseColor.png", files[0], files[1], files[2]}, "T_", std::nullopt);
    INFO(fileProblem(set));
    CHECK(fileProblem(set).empty());
    const ExportMaterial* shade = materialOf(set, "Lamp_Shade");
    REQUIRE(shade);
    CHECK(shade->extraTextures.at(MapChannel::Emission) == "Textures/T_Lamp_Shade_Emission.png");
    CHECK(shade->extraTextures.at(MapChannel::CoatNormal) == "Textures/T_Lamp_Shade_CoatNormal.png");
    REQUIRE(shade->surfaceValues);
    CHECK(shade->surfaceValues->emissionStrength == 5.0);
    REQUIRE(shade->settings.emissiveColour);
    CHECK(shade->settings.emissiveStrength == 5.0);

    const nlohmann::json file = asJson(set);
    for (const nlohmann::json& entry : file["materials"]) {
        if (entry["key"] == "Lamp_Shade") {
            CHECK(entry["textures"]["emission"] == "Textures/T_Lamp_Shade_Emission.png");
            CHECK(entry.contains("description"));
        } else {
            CHECK_FALSE(entry["textures"].contains("emission"));
            CHECK_FALSE(entry.contains("surface_values"));
            CHECK_FALSE(entry.contains("description"));
        }
    }
}

TEST_CASE("one colour pictures become values and merged pictures are found by each material", "[core][export][exportmaterials]")
{
    // Issue 182: the glass base colour and opacity pictures hold one colour, the oak roughness was written once as
    // the oak normal's file (equal content), and a white occlusion picture shows nothing.
    std::vector<BuiltMaterial> list = house();
    list.push_back(built("Hall_Floor", "slate", "", "", {0, 5}));
    ExportTextureFacts facts;
    facts.names["T_OakPlanks_Roughness"] = "T_OakPlanks_Normal.png";
    facts.values["T_Glass_BaseColor.png"] = {0.8, 0.88, 0.92};
    facts.values["T_Glass_Opacity.png"] = {0.25, 0.25, 0.25};
    facts.values["T_Slate_Occlusion.png"] = {1.0, 1.0, 1.0};
    std::vector<std::string> textures{"T_OakPlanks_BaseColor.png", "T_OakPlanks_Normal.png", "T_Glass_BaseColor.png",
                                      "T_Glass_Opacity.png", "T_Slate_BaseColor.png", "T_Slate_Occlusion.png"};
    const ExportMaterialSet set = exportMaterialSet(list, {}, {}, textures, "T_", std::nullopt, facts);

    const ExportMaterial* oak = materialOf(set, "OakPlanks");
    REQUIRE(oak);
    CHECK(oak->textures[2] == "Textures/T_OakPlanks_Normal.png");
    CHECK(oak->textures[1] == "Textures/T_OakPlanks_Normal.png");

    const ExportMaterial* glass = materialOf(set, "Neutral_Glass");
    REQUIRE(glass);
    CHECK(glass->textures[0].empty());
    CHECK(glass->textures[4].empty());
    CHECK(glass->baseColour[0] == Catch::Approx(0.6038).margin(0.001));
    CHECK(glass->opacity == Catch::Approx(0.25));
    CHECK(glass->blend == MaterialBlend::Translucent);

    const ExportMaterial* slate = materialOf(set, "Slate");
    REQUIRE(slate);
    CHECK(slate->textures[0] == "Textures/T_Slate_BaseColor.png");
    CHECK(slate->textures[5].empty());
    CHECK(fileProblem(set).empty());

    // Without facts nothing changes.
    const ExportMaterialSet plain = exportMaterialSet(list, {}, {}, textures, "T_", std::nullopt);
    CHECK(materialOf(plain, "Neutral_Glass")->textures[4] == "Textures/T_Glass_Opacity.png");
    CHECK(materialOf(plain, "OakPlanks")->textures[2].empty());
}

TEST_CASE("glass is known by its mark or transmission, never by an asset material's name", "[core][export][exportmaterials]")
{
    // Issues 185 and 191.
    BuiltMaterial marked = built("Material.002", "", "", "cabinet", {0, 4});
    marked.glass = true;
    BuiltMaterial named = built("Glass", "", "", "lamp", {0, 4});
    BuiltMaterial clear = built("Pane", "", "", "door", {0});
    clear.extraMaps[MapChannel::Transmission] = fs::path("D:/Images/Pane_transmission.png");
    const std::vector<std::string> textures{"Cabinet_Material_BaseColor.png", "Cabinet_Material_Opacity.png",
                                            "Lamp_Glass_BaseColor.png", "Lamp_Glass_Opacity.png", "Door_Pane_BaseColor.png"};
    const ExportMaterialSet set = exportMaterialSet({marked, named, clear}, {}, {}, textures, "", std::nullopt);

    const ExportMaterial* cabinet = materialOf(set, "Cabinet_Material");
    REQUIRE(cabinet);
    CHECK(cabinet->materialClass == MaterialClass::Glass);
    CHECK(cabinet->blend == MaterialBlend::Translucent);
    CHECK(cabinet->twoSided);

    const ExportMaterial* lamp = materialOf(set, "Lamp_Glass");
    REQUIRE(lamp);
    CHECK(lamp->materialClass != MaterialClass::Glass);
    CHECK(lamp->blend == MaterialBlend::Masked);
    // A cut-out material of an asset is a thin card, so it shows both sides.
    CHECK(lamp->twoSided);

    const ExportMaterial* door = materialOf(set, "Door_Pane");
    REQUIRE(door);
    CHECK(door->materialClass == MaterialClass::Glass);
    CHECK(door->blend == MaterialBlend::Translucent);
}

TEST_CASE("an opacity picture of one colour is never a cut-out", "[core][export][exportmaterials]")
{
    const BuiltMaterial sheer = built("Sheer", "", "", "curtain", {0, 4});
    const BuiltMaterial solid = built("Solid", "", "", "blind", {0, 4});
    const BuiltMaterial leaf = built("Leaf", "", "", "plant", {0, 4});
    const std::vector<std::string> textures{"Curtain_Sheer_BaseColor.png", "Curtain_Sheer_Opacity.png",
                                            "Blind_Solid_BaseColor.png", "Blind_Solid_Opacity.png",
                                            "Plant_Leaf_BaseColor.png", "Plant_Leaf_Opacity.png"};
    ExportTextureFacts facts;
    facts.values["Curtain_Sheer_Opacity.png"] = {0.5, 0.5, 0.5};
    facts.values["Blind_Solid_Opacity.png"] = {1.0, 1.0, 1.0};
    const ExportMaterialSet set = exportMaterialSet({sheer, solid, leaf}, {}, {}, textures, "", std::nullopt, facts);

    // An even half opacity can only be blended: as a cut-out it would be fully there or fully gone.
    const ExportMaterial* curtain = materialOf(set, "Curtain_Sheer");
    REQUIRE(curtain);
    CHECK(curtain->textures[4].empty());
    CHECK(curtain->opacity == 0.5);
    CHECK(curtain->blend == MaterialBlend::Translucent);
    CHECK(curtain->twoSided);

    const ExportMaterial* blind = materialOf(set, "Blind_Solid");
    REQUIRE(blind);
    CHECK(blind->blend == MaterialBlend::Opaque);
    CHECK_FALSE(blind->twoSided);

    // A real cut-out picture stays masked and shows both sides.
    const ExportMaterial* plant = materialOf(set, "Plant_Leaf");
    REQUIRE(plant);
    CHECK(plant->textures[4] == "Textures/Plant_Leaf_Opacity.png");
    CHECK(plant->blend == MaterialBlend::Masked);
    CHECK(plant->twoSided);
    CHECK(fileProblem(set).empty());
}

TEST_CASE("what an asset's model file says about sides and alpha reaches the materials file", "[core][export][exportmaterials]")
{
    BuiltMaterial cloth = built("Cloth", "", "", "flag");
    cloth.source.twoSided = true;
    BuiltMaterial plain = built("Plain", "", "", "flag");
    BuiltMaterial leaf = built("Leaf", "", "", "plant", {0, 4});
    BuiltMaterial fern = built("Fern", "", "", "plant", {0, 4});
    fern.source.alphaMode = "mask";
    fern.source.alphaCutoff = 0.3;
    BuiltMaterial smoke = built("Smoke", "", "", "fire", {0, 4});
    smoke.source.alphaMode = "blend";
    BuiltMaterial veil = built("Veil", "", "", "fire", {0, 4});
    veil.source.alphaMode = "blend";
    veil.source.twoSided = true;
    BuiltMaterial wall = built("Living_Wall", "red_brick");
    wall.source.twoSided = true;
    const std::vector<std::string> textures{"Plant_Leaf_Opacity.png", "Plant_Fern_Opacity.png", "Fire_Smoke_Opacity.png",
                                            "Fire_Veil_Opacity.png"};
    const ExportMaterialSet set = exportMaterialSet({cloth, plain, leaf, fern, smoke, veil, wall}, {}, {}, textures, "", std::nullopt);

    // An opaque material the file calls double sided shows both sides; one it does not stays one sided.
    REQUIRE(materialOf(set, "Flag_Cloth"));
    CHECK(materialOf(set, "Flag_Cloth")->blend == MaterialBlend::Opaque);
    CHECK(materialOf(set, "Flag_Cloth")->twoSided);
    CHECK_FALSE(materialOf(set, "Flag_Cloth")->opacityClip.has_value());
    REQUIRE(materialOf(set, "Flag_Plain"));
    CHECK_FALSE(materialOf(set, "Flag_Plain")->twoSided);

    // A cut-out is cut at the file's own level, or at one half when the file names none.
    REQUIRE(materialOf(set, "Plant_Leaf"));
    CHECK(materialOf(set, "Plant_Leaf")->blend == MaterialBlend::Masked);
    CHECK(materialOf(set, "Plant_Leaf")->opacityClip == kAssetOpacityClip);
    REQUIRE(materialOf(set, "Plant_Fern"));
    CHECK(materialOf(set, "Plant_Fern")->blend == MaterialBlend::Masked);
    CHECK(materialOf(set, "Plant_Fern")->opacityClip == 0.3);
    CHECK(materialOf(set, "Plant_Fern")->twoSided);

    // A material the file calls blended is faded, not cut, and shows both sides only when the file says so.
    REQUIRE(materialOf(set, "Fire_Smoke"));
    CHECK(materialOf(set, "Fire_Smoke")->blend == MaterialBlend::Translucent);
    CHECK_FALSE(materialOf(set, "Fire_Smoke")->twoSided);
    CHECK_FALSE(materialOf(set, "Fire_Smoke")->opacityClip.has_value());
    REQUIRE(materialOf(set, "Fire_Veil"));
    CHECK(materialOf(set, "Fire_Veil")->blend == MaterialBlend::Translucent);
    CHECK(materialOf(set, "Fire_Veil")->twoSided);

    // Only an asset's material takes the file's word: a building surface is as before.
    REQUIRE(materialOf(set, "RedBrick"));
    CHECK_FALSE(materialOf(set, "RedBrick")->twoSided);

    CHECK(fileProblem(set).empty());
    const Json file = exportMaterialsToJson(set, "House");
    for (const Json& entry : file["materials"]) {
        const std::string key = entry["key"].get<std::string>();
        if (key == "Plant_Fern") {
            CHECK(entry["opacity_clip"] == 0.3);
        } else if (key == "Plant_Leaf") {
            CHECK(entry["opacity_clip"] == 0.5);
        } else {
            CHECK_FALSE(entry.contains("opacity_clip"));
        }
    }
}

TEST_CASE("asset materials named X and X.001 keep their own slots, keys and textures", "[core][export][exportmaterials]")
{
    // The concrete planter of issue 284: flowerBox and flowerBox.001 are two materials with maps of their own. The
    // build scene may have renamed them, so the slot comes from the asset's own name.
    BuiltMaterial box = built("flowerBox.002", "", "", "planter_concrete_long", {0, 1});
    box.sourceName = "flowerBox";
    BuiltMaterial second = built("flowerBox.003", "", "", "planter_concrete_long", {0, 1});
    second.sourceName = "flowerBox.001";
    BuiltMaterial glass = built("AR3DMat Architectural Clear Glass.001", "", "", "lamp_user_3", {0});
    glass.sourceName = "AR3DMat Architectural Clear Glass.001";
    const std::vector<std::string> textures{"T_PlanterConcreteLong_flowerBox_BaseColor.jpg", "T_PlanterConcreteLong_flowerBox_Normal.jpg",
                                            "T_PlanterConcreteLong_flowerBox_001_BaseColor.jpg",
                                            "T_PlanterConcreteLong_flowerBox_001_Normal.png",
                                            "T_LampUser3_AR3DMat_Architectural_Clear_Glass_001_BaseColor.png"};
    const ExportMaterialSet set = exportMaterialSet({box, second, glass}, {}, {}, textures, "T_", std::nullopt);

    REQUIRE(slotOf(set, "PlanterConcreteLong_flowerBox"));
    REQUIRE(slotOf(set, "PlanterConcreteLong_flowerBox_001"));
    REQUIRE(slotOf(set, "LampUser3_AR3DMat_Architectural_Clear_Glass_001"));
    CHECK(slotOf(set, "PlanterConcreteLong_flowerBox")->material == "PlanterConcreteLong_flowerBox");
    CHECK(slotOf(set, "PlanterConcreteLong_flowerBox_001")->material == "PlanterConcreteLong_flowerBox_001");
    const ExportMaterial* first = materialOf(set, "PlanterConcreteLong_flowerBox");
    const ExportMaterial* numbered = materialOf(set, "PlanterConcreteLong_flowerBox_001");
    REQUIRE(first);
    REQUIRE(numbered);
    CHECK(first->textures[0] == "Textures/T_PlanterConcreteLong_flowerBox_BaseColor.jpg");
    CHECK(numbered->textures[0] == "Textures/T_PlanterConcreteLong_flowerBox_001_BaseColor.jpg");
    CHECK(numbered->textures[1] == "Textures/T_PlanterConcreteLong_flowerBox_001_Normal.png");
    CHECK(set.materials.size() == 3);
}

TEST_CASE("an asset material from a build without source names keeps the old slot name", "[core][export][exportmaterials]")
{
    const ExportMaterialSet set = exportMaterialSet({built("Fabric.001", "", "", "sofa", {0})}, {}, {}, {}, "T_", std::nullopt);
    CHECK(slotOf(set, "Sofa_Fabric") != nullptr);
}

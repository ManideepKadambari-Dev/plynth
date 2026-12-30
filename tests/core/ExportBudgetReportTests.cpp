#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/ExportBudgetReport.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace plynth;
using plynth::test::schemaProblem;

namespace {

// Turns ordered JSON into the plain kind the validator takes.
nlohmann::json plain(const Json& j)
{
    return nlohmann::json::parse(j.dump());
}

// A material set with some building materials and some furniture materials.
ExportMaterialSet materialSet(int building, int furniture)
{
    ExportMaterialSet set;
    for (int i = 0; i < building; ++i) {
        ExportMaterial m;
        m.key = "Building" + std::to_string(100 + i);
        m.name = "Building material " + std::to_string(100 + i);
        set.materials.push_back(m);
    }
    for (int i = 0; i < furniture; ++i) {
        ExportMaterial m;
        m.key = "Chair_Wood" + std::to_string(i);
        m.asset = "chair_oak";
        m.name = "Wood";
        set.materials.push_back(m);
    }
    return set;
}


}







TEST_CASE("budget: one colour pictures written as 4 by 4 are not counted as made smaller", "[core][export][budget]") {
    ExportBudgetReport r;
    ExportTextureOutput flat;
    flat.file = "Oak_Roughness.png";
    flat.width = 4;
    flat.height = 4;
    flat.sourceWidth = 2048;
    flat.sourceHeight = 2048;
    flat.constant = true;
    ExportTextureOutput capped;
    capped.file = "Oak_BaseColor.png";
    capped.width = 1024;
    capped.height = 1024;
    capped.sourceWidth = 4096;
    capped.sourceHeight = 4096;
    r.textures = {flat, flat, capped};
    r.textures[1].file = "Oak_Metallic.png";
    const std::vector<ExportTextureReduction> reduced = reducedTextures(r);
    REQUIRE(reduced.size() == 1);
    REQUIRE(reduced[0].file == "Oak_BaseColor.png");

    const QualityCheckResult check = budgetCheck(r, ExportShaping{});
    REQUIRE(check.message.find("The texture caps made 1 texture smaller. 2 pictures of one colour were written as 4 "
                               "by 4 pixels, with nothing lost.") != std::string::npos);

    Status status;
    const Json json = exportBudgetToJson(r);
    REQUIRE(json["textures"][0]["constant"] == true);
    REQUIRE_FALSE(json["textures"][2].contains("constant"));
    const std::optional<ExportBudgetReport> back = exportBudgetFromJson(json, status);
    plynth::test::requireOk(status);
    REQUIRE(back);
    REQUIRE(back->textures == r.textures);
}

TEST_CASE("budget: one colour pictures a GLB carries as values are named as values", "[core][export][budget]") {
    ExportBudgetReport r;
    ExportTextureOutput flat;
    flat.file = "Oak_Roughness.png";
    flat.width = 4;
    flat.height = 4;
    flat.sourceWidth = 2048;
    flat.sourceHeight = 2048;
    flat.constant = true;
    flat.value = true;
    r.textures = {flat, flat};
    r.textures[1].file = "Oak_Metallic.png";
    REQUIRE(budgetCheck(r, ExportShaping{}).message.find(
                " 2 pictures of one colour were written as material values, with nothing lost.") != std::string::npos);

    r.textures.resize(1);
    REQUIRE(budgetCheck(r, ExportShaping{}).message.find(
                " 1 picture of one colour was written as a material value, with nothing lost.") != std::string::npos);

    ExportTextureOutput normal = flat;
    normal.file = "Oak_Normal.png";
    normal.value = false;
    r.textures = {flat, flat, normal};
    r.textures[1].file = "Oak_Metallic.png";
    const QualityCheckResult mixed = budgetCheck(r, ExportShaping{});
    REQUIRE(mixed.message.find(" 3 pictures of one colour were written without loss: 2 as material values and 1 as 4 by 4 "
                               "pixels.") != std::string::npos);
    REQUIRE(mixed.message.find("made smaller") == std::string::npos);

    Status status;
    const Json json = exportBudgetToJson(r);
    REQUIRE(json["textures"][0]["value"] == true);
    REQUIRE_FALSE(json["textures"][2].contains("value"));
    const std::optional<ExportBudgetReport> back = exportBudgetFromJson(json, status);
    plynth::test::requireOk(status);
    REQUIRE(back);
    REQUIRE(back->textures == r.textures);
}

TEST_CASE("the instances file lists sorted meshes with sorted rounded placements", "[core][export][budget][schema]") {
    ExportInstancesOutput instances;
    instances.file = "Flat_Instances.fbx";
    instances.objects = 6;
    instances.triangles = 700;
    ExportInstanceMesh window;
    window.mesh = {"SM_Window", 1, 200, false};
    window.asset = "window_small";
    window.kind = "window";
    ExportPlacement w1;
    w1.id = "o2";
    w1.group = "structure";
    w1.matrix = {1, 0, 0, 1.0000000004, 0, 1, 0, 0, 0, 0, 1, -0.0000000001, 0, 0, 0, 1};
    window.placements = {w1};
    ExportInstanceMesh chair;
    chair.mesh = {"SM_Chair", 2, 500, false};
    chair.mirrored = true;
    chair.asset = "chair_oak";
    chair.kind = "item";
    ExportPlacement c1;
    c1.id = "i9";
    c1.group = "furniture_r4";
    c1.matrix = {-1, 0, 0, 3, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    ExportPlacement c2 = c1;
    c2.id = "i3";
    ExportPlacement c3 = c2;
    c3.matrix[3] = 1.5;
    ExportPlacement dressing = c1;
    dressing.id = "";
    chair.placements = {c1, c2, c3, dressing};
    instances.meshes = {window, chair};

    const Json json = exportInstancesToJson(instances, "Flat");
    INFO(schemaProblem("export-instances.schema.json", plain(json)));
    REQUIRE(schemaProblem("export-instances.schema.json", plain(json)).empty());
    REQUIRE(json["format"] == "plynth-export-instances");
    REQUIRE(json["building"] == "Flat");
    REQUIRE(json["file"] == "Flat_Instances.fbx");
    REQUIRE(json["meshes"].size() == 2);
    REQUIRE(json["meshes"][0]["mesh"] == "SM_Chair");
    REQUIRE(json["meshes"][1]["mesh"] == "SM_Window");
    REQUIRE(json["meshes"][0]["mirrored"] == true);
    const Json& placements = json["meshes"][0]["placements"];
    REQUIRE(placements.size() == 4);
    REQUIRE(placements[0]["id"].is_null());
    REQUIRE(placements[1]["id"] == "i3");
    REQUIRE(placements[1]["matrix"][3] == 1.5);
    REQUIRE(placements[2]["id"] == "i3");
    REQUIRE(placements[2]["matrix"][3] == 3.0);
    REQUIRE(placements[3]["id"] == "i9");
    const Json& matrix = json["meshes"][1]["placements"][0]["matrix"];
    REQUIRE(matrix[3] == 1.0);
    REQUIRE(matrix[11] == 0.0);
    REQUIRE(matrix.size() == 16);

    // The same content in another order gives the same file.
    ExportInstancesOutput shuffled = instances;
    std::reverse(shuffled.meshes.begin(), shuffled.meshes.end());
    std::reverse(shuffled.meshes[1].placements.begin(), shuffled.meshes[1].placements.end());
    REQUIRE(exportInstancesToJson(shuffled, "Flat") == json);
}


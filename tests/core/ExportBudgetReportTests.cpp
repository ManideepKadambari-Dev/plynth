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

// A worker result with a file of two floor meshes, an instances file, two textures and two items.
ExportWorkerOutput workerOutput()
{
    ExportWorkerOutput out;
    out.written = true;
    out.objects = 20;
    out.triangles = 100000;
    ExportFileOutput file;
    file.group = "building";
    file.file = "Flat.fbx";
    file.objects = 20;
    file.triangles = 100000;
    file.slotCount = 61 + 9;
    file.meshes = {{"SM_Flat_f1", 61, 60000, false}, {"SM_Flat_f1_Glass", 2, 1000, true}, {"SM_Flat_f2", 7, 39000, false}};
    out.files.push_back(file);

    ExportTextureOutput big;
    big.file = "T_Wood_BaseColor.jpg";
    big.width = 2048;
    big.height = 1024;
    big.sourceWidth = 4096;
    big.sourceHeight = 2048;
    big.bytes = 2000000;
    ExportTextureOutput packed;
    packed.file = "T_Brick_ORM.png";
    packed.width = 1024;
    packed.height = 1024;
    packed.sourceWidth = 1024;
    packed.sourceHeight = 1024;
    packed.bytes = 500000;
    packed.packed = {"occlusion", "roughness", "metallic"};
    out.textureFiles = {big, packed};

    out.items = {{"table", "asset", 1, false, false, 8000}, {"chair_oak", "asset", 12, true, false, 3400}};

    ExportInstancesOutput instances;
    instances.file = "Flat_Instances.fbx";
    instances.objects = 4;
    instances.triangles = 3400;
    ExportInstanceMesh chair;
    chair.mesh = {"SM_ChairOak", 2, 3400, false};
    chair.asset = "chair_oak";
    chair.kind = "item";
    for (int i = 0; i < 12; ++i) {
        ExportPlacement p;
        p.id = "i" + std::to_string(i);
        p.group = "furniture_r4";
        p.matrix = {1, 0, 0, i * 0.5, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        chair.placements.push_back(p);
    }
    instances.meshes.push_back(chair);
    out.instances = instances;
    out.hiddenFacesRemoved = 1340;
    out.hiddenTrianglesRemoved = 2100;
    return out;
}

}

TEST_CASE("budget: 17 building materials warn and 16 pass, furniture is not counted", "[core][export][budget]") {
    const ExportBudget budget;
    const ExportShaping shaping;
    ExportWorkerOutput out;

    const ExportMaterialSet sixteen = materialSet(16, 9);
    const ExportBudgetReport ok = measureExportBudget(budget, out, &sixteen);
    REQUIRE(ok.materials == 16);
    REQUIRE(ok.furnitureMaterials == 9);
    const QualityCheckResult pass = budgetCheck(ok, shaping);
    REQUIRE(pass.id == "budget");
    REQUIRE(pass.name == "Game budget");
    REQUIRE(pass.phase == QualityPhase::Scene);
    REQUIRE(pass.status == QualityStatus::Pass);
    REQUIRE(pass.findings.empty());
    REQUIRE(pass.message == "Within the game budget: 16 of 16 materials, 0 of 3 million triangles.");

    const ExportMaterialSet seventeen = materialSet(17, 0);
    const ExportBudgetReport over = measureExportBudget(budget, out, &seventeen);
    const QualityCheckResult warn = budgetCheck(over, shaping);
    REQUIRE(warn.status == QualityStatus::Warning);
    REQUIRE(warn.findings.size() == 1);
    REQUIRE(warn.findings[0].message.find("17 materials") != std::string::npos);
    REQUIRE(warn.findings[0].message.find("budget is 16") != std::string::npos);
    REQUIRE(warn.findings[0].message.find("Building material 100") != std::string::npos);
    REQUIRE(warn.findings[0].message.find("Building material 116") != std::string::npos);
}

TEST_CASE("budget: an unmeasured export has nothing counted and a smaller budget is read", "[core][export][budget]") {
    const ExportBudgetReport none = measureExportBudget(ExportBudget{}, ExportWorkerOutput{}, nullptr);
    REQUIRE(none.slotCount == 0);
    REQUIRE(none.materials == 0);
    REQUIRE(none.drawnTriangles == 0);
    REQUIRE(none.textures.empty());

    ExportBudget small;
    small.materials = 2;
    const ExportMaterialSet three = materialSet(3, 0);
    REQUIRE(budgetCheck(measureExportBudget(small, ExportWorkerOutput{}, &three), {}).status == QualityStatus::Warning);
}

TEST_CASE("budget: slots, textures, triangles and items of a worker result", "[core][export][budget]") {
    const ExportMaterialSet materials = materialSet(12, 3);
    const ExportBudgetReport r = measureExportBudget(ExportBudget{}, workerOutput(), &materials);
    REQUIRE(r.materials == 12);
    REQUIRE(r.slotCount == 61 + 2 + 7 + 2);
    REQUIRE(r.maxMeshSlots == 61);
    REQUIRE(r.maxSlotsMesh == "SM_Flat_f1");
    REQUIRE(r.textures.size() == 2);
    REQUIRE(r.textures[0].file == "T_Brick_ORM.png");
    REQUIRE(r.textureBytes == 2500000);
    REQUIRE(r.drawnTriangles == 100000 + 12 * 3400);
    REQUIRE(r.uniqueTriangles == 100000 + 3400);
    REQUIRE(r.instanceMeshes == 1);
    REQUIRE(r.placements == 12);
    REQUIRE(r.hiddenFacesRemoved == 1340);
    REQUIRE(r.hiddenTrianglesRemoved == 2100);
    REQUIRE(r.items.size() == 2);
    REQUIRE(r.items[0].name == "table");
    REQUIRE(r.items[1].name == "chair_oak");

    const QualityCheckResult check = budgetCheck(r, ExportShaping{});
    REQUIRE(check.status == QualityStatus::Pass);
    REQUIRE(check.message == "Within the game budget: 12 of 16 materials, 141 thousand of 3 million triangles. "
                             "The texture caps made 1 texture smaller.");
}

TEST_CASE("budget: every warning names its thing and the check is never a failure", "[core][export][budget]") {
    ExportBudget budget;
    budget.materials = 1;
    budget.textureSize = 1024;
    budget.buildingTriangles = 100000;
    budget.itemTriangles = 5000;
    ExportShaping shaping;
    shaping.maxMeshSlots = 64;
    const ExportMaterialSet materials = materialSet(2, 0);
    ExportWorkerOutput out = workerOutput();
    out.files[0].meshes[0].slotCount = 80;
    const ExportBudgetReport r = measureExportBudget(budget, out, &materials);
    const QualityCheckResult check = budgetCheck(r, shaping);
    REQUIRE(check.status == QualityStatus::Warning);
    // Materials, one texture too wide, triangles, one item and one mesh with too many slots.
    REQUIRE(check.findings.size() == 5);
    const auto has = [&](const std::string& part) {
        return std::any_of(check.findings.begin(), check.findings.end(),
                           [&](const QualityFinding& f) { return f.message.find(part) != std::string::npos; });
    };
    REQUIRE(has("2 materials"));
    REQUIRE(has("T_Wood_BaseColor.jpg is 2048 by 1024"));
    REQUIRE(has("The building draws 141 thousand triangles and the budget is 100 thousand."));
    REQUIRE(has("The item table has 8000 triangles"));
    REQUIRE(has("The mesh SM_Flat_f1 has 80 material slots and the most allowed is 64"));
    REQUIRE(std::any_of(check.findings.begin(), check.findings.end(), [](const QualityFinding& f) { return f.object == "table"; }));

    // Without a slot limit in the shaping the mesh is not named.
    REQUIRE(budgetCheck(r, ExportShaping{}).findings.size() == 4);
    // The check never fails, however far over.
    ExportBudget tiny;
    tiny.materials = 1;
    tiny.buildingTriangles = 1000;
    tiny.itemTriangles = 100;
    tiny.textureSize = 128;
    REQUIRE(budgetCheck(measureExportBudget(tiny, out, &materials), shaping).status == QualityStatus::Warning);
}

TEST_CASE("budget: the meshes without collision are listed and round trip", "[core][export][budget][schema]") {
    const ExportMaterialSet materials = materialSet(5, 2);
    ExportWorkerOutput out = workerOutput();
    const ExportBudgetReport none = measureExportBudget(ExportBudget{}, out, &materials);
    REQUIRE(none.noCollision.empty());
    REQUIRE_FALSE(exportBudgetToJson(none).contains("no_collision"));

    out.noCollision = {"SM_Flat_Cup_cccccc", "SM_Flat_Door_dddddd"};
    const ExportBudgetReport r = measureExportBudget(ExportBudget{}, out, &materials);
    REQUIRE(r.noCollision == out.noCollision);
    const Json json = exportBudgetToJson(r);
    REQUIRE(json["no_collision"] == Json::array({"SM_Flat_Cup_cccccc", "SM_Flat_Door_dddddd"}));
    Status status;
    const std::optional<ExportBudgetReport> back = exportBudgetFromJson(json, status);
    plynth::test::requireOk(status);
    REQUIRE(back);
    REQUIRE(*back == r);
    Json broken = json;
    broken["no_collision"] = "none";
    REQUIRE_FALSE(exportBudgetFromJson(broken, status));
    REQUIRE(status.code == ErrorCode::BadFile);
}

TEST_CASE("budget: the report form round trips and validates", "[core][export][budget][schema]") {
    const ExportMaterialSet materials = materialSet(5, 2);
    const ExportBudgetReport r = measureExportBudget(ExportBudget{}, workerOutput(), &materials);
    const Json json = exportBudgetToJson(r);
    REQUIRE(json.contains("limits"));
    REQUIRE(json.at("limits").at("materials") == 16);
    REQUIRE(json["drawn_triangles"] == 100000 + 12 * 3400);
    REQUIRE(json["items"][0]["name"] == "table");
    REQUIRE(json["textures"][1]["packed"].empty());
    REQUIRE(json["textures"][0]["packed"] == Json::array({"occlusion", "roughness", "metallic"}));

    Status status;
    const std::optional<ExportBudgetReport> back = exportBudgetFromJson(json, status);
    plynth::test::requireOk(status);
    REQUIRE(back);
    REQUIRE(*back == r);

    // A report written before the field has nothing; a field of the wrong type is a bad file.
    REQUIRE_FALSE(exportBudgetFromJson(Json(nullptr), status));
    plynth::test::requireOk(status);
    Json broken = json;
    broken["slots"] = "many";
    REQUIRE_FALSE(exportBudgetFromJson(broken, status));
    REQUIRE(status.code == ErrorCode::BadFile);
    broken = json;
    broken.erase("limits");
    REQUIRE_FALSE(exportBudgetFromJson(broken, status));
    REQUIRE(status.code == ErrorCode::BadFile);

    // The default report validates inside a report document through the export report schema.
    const nlohmann::json budgetOnly = plain(json);
    nlohmann::json schema = nlohmann::json::parse(plynth::test::readTextFile(std::filesystem::path(PLYNTH_SCHEMA_DIR) / "export-report.schema.json"));
    REQUIRE(schema["properties"].contains("budget"));
    // material_names, hidden_triangles_removed, reduced and orm_saved_bytes are the keys that are not required.
    REQUIRE(schema["properties"]["budget"]["required"].size() == budgetOnly.size() - 4);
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

TEST_CASE("budget: the sheets of the worker's result go into the report and round trip", "[core][export][budget][sheets]") {
    const ExportMaterialSet materials = materialSet(5, 2);
    const ExportBudgetReport plain = measureExportBudget(ExportBudget{}, workerOutput(), &materials);
    CHECK(plain.sheets.is_null());
    CHECK_FALSE(exportBudgetToJson(plain).contains("sheets"));

    ExportWorkerOutput out = workerOutput();
    out.sheets = Json{{"atlas", Json{{"mode", "atlas"}, {"materials_before", 6}, {"materials_after", 3}}}};
    const ExportBudgetReport r = measureExportBudget(ExportBudget{}, out, &materials);
    REQUIRE(r.sheets.contains("atlas"));
    const Json json = exportBudgetToJson(r);
    CHECK(json.at("sheets").at("atlas").at("materials_after") == 3);

    Status status;
    const std::optional<ExportBudgetReport> back = exportBudgetFromJson(json, status);
    plynth::test::requireOk(status);
    REQUIRE(back);
    CHECK(*back == r);

    Json broken = json;
    broken["sheets"] = 4;
    CHECK_FALSE(exportBudgetFromJson(broken, status));
    CHECK(status.code == ErrorCode::BadFile);
}

#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/ExportBudgetReport.h>
#include <plynth/core/PerformanceReport.h>
#include <plynth/core/ProjectJson.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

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

// The two floors of the test building.
std::vector<PerformanceFloorName> twoFloors()
{
    return {{"f1", "Ground"}, {"f2", "Upper"}};
}

// A mesh with slots, triangles, a floor and the materials it shows.
ExportMeshOutput mesh(const std::string& name, int slots, long long triangles, const std::string& floor,
                      std::vector<std::string> materials)
{
    ExportMeshOutput m;
    m.name = name;
    m.slotCount = slots;
    m.triangles = triangles;
    m.floor = floor;
    m.materials = std::move(materials);
    return m;
}

// A picture of a given size; memory 0 makes the report work it out.
ExportTextureOutput picture(const std::string& file, int side, long long memory = 0)
{
    ExportTextureOutput t;
    t.file = file;
    t.width = side;
    t.height = side;
    t.sourceWidth = side;
    t.sourceHeight = side;
    t.memory = memory;
    return t;
}

// A material set where the slot "Brick" shows two pictures and the slot "Oak" shows one.
ExportMaterialSet materials()
{
    ExportMaterialSet set;
    ExportMaterial brick;
    brick.key = "Brick";
    brick.textures[0] = "Textures/Brick_BaseColor.jpg";
    brick.ormTexture = "Textures/T_Brick_ORM.png";
    ExportMaterial oak;
    oak.key = "Oak";
    oak.textures[0] = "Textures/Oak_BaseColor.jpg";
    set.materials = {brick, oak};
    ExportSlot brickSlot;
    brickSlot.slot = "Brick";
    brickSlot.material = "Brick";
    ExportSlot oakSlot;
    oakSlot.slot = "Oak";
    oakSlot.material = "Oak";
    set.slotList = {brickSlot, oakSlot};
    return set;
}

// A worker result of two floors, a mesh joined across both, one instanced chair and three lights.
ExportWorkerOutput workerOutput()
{
    ExportWorkerOutput out;
    out.written = true;
    ExportFileOutput file;
    file.group = "building";
    file.file = "Flat.fbx";
    ExportMeshOutput joined = mesh("SM_Joined", 4, 3000, "", {"Brick", "Oak"});
    joined.floorTriangles = {{"f1", 2000}, {"f2", 1000}};
    file.meshes = {mesh("SM_f1", 3, 1000, "f1", {"Brick"}), mesh("SM_f2", 2, 500, "f2", {"Oak"}), joined,
                   mesh("SM_Site", 0, 40, "site", {})};
    out.files.push_back(file);

    ExportInstanceMesh chair;
    chair.mesh = mesh("SM_Chair", 2, 200, "", {"Oak"});
    ExportPlacement a;
    a.floor = "f1";
    ExportPlacement b;
    b.floor = "f1";
    ExportPlacement c;
    c.floor = "f2";
    chair.placements = {a, b, c};
    ExportInstancesOutput instances;
    instances.meshes = {chair};
    out.instances = instances;

    out.textureFiles = {picture("Brick_BaseColor.jpg", 1024, 1000), picture("T_Brick_ORM.png", 512, 300),
                        picture("Oak_BaseColor.jpg", 2048), picture("Unused.png", 256, 50)};
    out.lights = {{"Light_f1_l1", "f1", "point", true}, {"Light_f1_l2", "f1", "strip", false},
                  {"Light_f2_l3", "f2", "spot", true}};
    return out;
}

}

TEST_CASE("measurePerformance counts meshes, triangles and draw calls for each floor", "[core][performance]")
{
    const PerformanceReport report = measurePerformance(workerOutput(), nullptr, twoFloors());
    REQUIRE(report.measured);
    REQUIRE(report.floors.size() == 3);

    const PerformanceCounts& f1 = report.floors[0].counts;
    CHECK(report.floors[0].id == "f1");
    CHECK(report.floors[0].name == "Ground");
    // SM_f1 (3 slots) plus two chairs (2 slots each); the joined mesh gives f1 only its triangles.
    CHECK(f1.meshes == 3);
    CHECK(f1.triangles == 1000 + 2000 + 2 * 200);
    CHECK(f1.drawCalls == 3 + 2 * 2);

    const PerformanceCounts& f2 = report.floors[1].counts;
    CHECK(f2.meshes == 2);
    CHECK(f2.triangles == 500 + 1000 + 200);
    CHECK(f2.drawCalls == 2 + 2);

    // The joined mesh (4 slots) and the mesh outside every floor (no slots counts as one draw call).
    const PerformanceFloor& shared = report.floors[2];
    CHECK(shared.id.empty());
    CHECK(shared.name == "Not on one floor");
    CHECK(shared.counts.meshes == 2);
    CHECK(shared.counts.triangles == 40);
    CHECK(shared.counts.drawCalls == 4 + 1);

    CHECK(report.building.meshes == 7);
    CHECK(report.building.triangles == f1.triangles + f2.triangles + shared.counts.triangles);
    CHECK(report.building.drawCalls == f1.drawCalls + f2.drawCalls + shared.counts.drawCalls);
}

TEST_CASE("measurePerformance counts lights and the lights that cast shadows", "[core][performance]")
{
    const PerformanceReport report = measurePerformance(workerOutput(), nullptr, twoFloors());
    CHECK(report.floors[0].counts.lights == 2);
    CHECK(report.floors[0].counts.shadowLights == 1);
    CHECK(report.floors[1].counts.lights == 1);
    CHECK(report.floors[1].counts.shadowLights == 1);
    CHECK(report.building.lights == 3);
    CHECK(report.building.shadowLights == 2);
}

TEST_CASE("measurePerformance finds the texture memory each floor needs", "[core][performance]")
{
    const ExportMaterialSet set = materials();
    const PerformanceReport report = measurePerformance(workerOutput(), &set, twoFloors());

    // f1: Brick (base colour and ORM) and Oak through the chairs. The worker's memory is used when it is given.
    const long long oak = textureMemoryBytes(2048LL * 2048);
    CHECK(report.floors[0].counts.textures == 3);
    CHECK(report.floors[0].counts.textureMemory == 1000 + 300 + oak);
    // f2: Oak from its own mesh and the chair, counted once.
    CHECK(report.floors[1].counts.textures == 1);
    CHECK(report.floors[1].counts.textureMemory == oak);
    // The joined mesh shows Brick and Oak: its pictures sit in the shared row.
    CHECK(report.floors[2].counts.textures == 3);
    // The building holds every picture written, the unused one too.
    CHECK(report.building.textures == 4);
    CHECK(report.building.textureMemory == 1000 + 300 + oak + 50);
}

TEST_CASE("a picture a file carries as a value takes no memory", "[core][performance]")
{
    ExportWorkerOutput out = workerOutput();
    out.textureFiles[3].value = true;
    const PerformanceReport report = measurePerformance(out, nullptr, twoFloors());
    CHECK(report.building.textures == 3);
}

TEST_CASE("a result without mesh lists is counted from the file totals", "[core][performance]")
{
    ExportWorkerOutput out;
    ExportFileOutput file;
    file.group = "building";
    file.file = "Flat.fbx";
    file.objects = 5;
    file.triangles = 900;
    file.slotCount = 12;
    out.files.push_back(file);
    const PerformanceReport report = measurePerformance(out, nullptr, twoFloors());
    REQUIRE(report.floors.size() == 3);
    CHECK(report.floors[2].counts.triangles == 900);
    CHECK(report.floors[2].counts.drawCalls == 12);
    CHECK(report.building.meshes == 5);

    const PerformanceReport empty = measurePerformance(ExportWorkerOutput{}, nullptr, twoFloors());
    CHECK(empty.measured);
    CHECK(empty.floors.size() == 2);
    CHECK(empty.building == PerformanceCounts{});
}

TEST_CASE("performanceOver names each limit the building is over and nothing else", "[core][performance]")
{
    const PerformanceReport report = measurePerformance(workerOutput(), nullptr, twoFloors());
    CHECK(performanceOver(report, ExportBudget{}).empty());

    ExportBudget budget;
    budget.drawCalls = 10;
    budget.lights = 2;
    budget.shadowLights = 2;
    const std::vector<PerformanceOver> over = performanceOver(report, budget);
    REQUIRE(over.size() == 2);
    CHECK(over[0].limit == "draw_calls");
    CHECK(over[0].value == report.building.drawCalls);
    CHECK(over[0].budget == 10);
    CHECK(over[0].message == "The building makes " + std::to_string(report.building.drawCalls) + " draw calls and the budget is 10.");
    CHECK(over[1].limit == "lights");

    // At the limit is not over.
    budget.drawCalls = report.building.drawCalls;
    budget.lights = 3;
    CHECK(performanceOver(report, budget).empty());
    CHECK(performanceOver(PerformanceReport{}, ExportBudget{.drawCalls = 1}).empty());
}

TEST_CASE("the texture memory limit is checked against the building's textures", "[core][performance]")
{
    PerformanceReport report;
    report.measured = true;
    report.building.textureMemory = 300LL * 1024 * 1024;
    ExportBudget budget;
    budget.textureMemory = 256LL * 1024 * 1024;
    const std::vector<PerformanceOver> over = performanceOver(report, budget);
    REQUIRE(over.size() == 1);
    CHECK(over[0].limit == "texture_memory");
    CHECK(over[0].message == "The textures take 300 MB of memory and the budget is 256 MB.");
}

TEST_CASE("memoryWords uses plain units", "[core][performance]")
{
    CHECK(memoryWords(0) == "0 KB");
    CHECK(memoryWords(2048) == "2 KB");
    CHECK(memoryWords(5LL * 1024 * 1024) == "5 MB");
    CHECK(memoryWords(1610612736LL) == "1.5 GB");
}

TEST_CASE("the budget check warns for performance limits that are exceeded", "[core][performance]")
{
    ExportBudgetReport report;
    report.budget.drawCalls = 5;
    report.performance = measurePerformance(workerOutput(), nullptr, twoFloors());
    const QualityCheckResult check = budgetCheck(report, ExportShaping{});
    CHECK(check.status == QualityStatus::Warning);
    REQUIRE(check.findings.size() == 1);
    CHECK(check.findings[0].message.find("draw calls") != std::string::npos);

    report.budget.drawCalls.reset();
    CHECK(budgetCheck(report, ExportShaping{}).status == QualityStatus::Pass);
}

TEST_CASE("the performance report round trips through its JSON and matches the schema", "[core][performance][json]")
{
    const ExportMaterialSet set = materials();
    ExportBudgetReport report;
    report.budget.drawCalls = 5;
    report.performance = measurePerformance(workerOutput(), &set, twoFloors());

    const Json json = exportBudgetToJson(report);
    REQUIRE(json.contains("performance"));
    CHECK(json["limits"]["draw_calls"] == 5);
    CHECK_FALSE(json["limits"].contains("lights"));
    CHECK(json["performance"]["over"][0]["limit"] == "draw_calls");
    CHECK(json["performance"]["floors"].size() == 3);
    CHECK(json["performance"]["floors"][2]["id"] == "");

    Status status;
    const auto back = exportBudgetFromJson(json, status);
    test::requireOk(status);
    REQUIRE(back.has_value());
    CHECK(back->performance == report.performance);
    CHECK(back->budget.drawCalls == 5);
    CHECK(exportBudgetToJson(*back) == json);

    ExportBudgetReport old;
    CHECK_FALSE(exportBudgetToJson(old).contains("performance"));
    CHECK_FALSE(exportBudgetToJson(old)["limits"].contains("draw_calls"));
    Status oldStatus;
    const auto oldBack = exportBudgetFromJson(exportBudgetToJson(old), oldStatus);
    test::requireOk(oldStatus);
    CHECK_FALSE(oldBack->performance.measured);
}

TEST_CASE("a bad performance object is refused with where it is wrong", "[core][performance][json]")
{
    Status status;
    CHECK_FALSE(performanceFromJson(Json::parse(R"({"building": {}, "floors": []})"), status).has_value());
    CHECK(status.code == ErrorCode::BadFile);
    CHECK(status.where.find("/performance/building") == 0);
    CHECK_FALSE(performanceFromJson(Json(nullptr), status).has_value());
    CHECK(status.ok());
}

TEST_CASE("the performance limits are saved in project.json only when set", "[core][performance][json]")
{
    ProjectSettings settings;
    settings.name = "Games";
    Json json = settingsToJson(settings);
    CHECK_FALSE(json["budget"].contains("draw_calls"));
    CHECK_FALSE(json["budget"].contains("lights"));

    settings.budget.drawCalls = 2000;
    settings.budget.textureMemory = 536870912;
    settings.budget.lights = 12;
    settings.budget.shadowLights = 4;
    json = settingsToJson(settings);
    CHECK(json["budget"]["draw_calls"] == 2000);
    CHECK(json["budget"]["texture_memory_bytes"] == 536870912);
    CHECK(json["budget"]["lights"] == 12);
    CHECK(json["budget"]["shadow_lights"] == 4);
    CHECK(schemaProblem("project.schema.json", plain(json)) == "");

    const SettingsRead read = settingsFromJson(json);
    test::requireOk(read.status);
    CHECK(read.settings == settings);
    CHECK_FALSE(read.migrated);

    json["budget"]["shadow_lights"] = 40;
    CHECK_FALSE(settingsFromJson(json).status.ok());
    json["budget"]["shadow_lights"] = nullptr;
    json["budget"]["draw_calls"] = -4;
    CHECK_FALSE(settingsFromJson(json).status.ok());
}

TEST_CASE("checkExportBudget checks the performance limits", "[core][performance][budget]")
{
    const auto check = [](auto change) {
        ExportBudget b;
        change(b);
        return checkExportBudget(b);
    };
    CHECK(check([](ExportBudget& b) { b.drawCalls = 1; }).ok());
    CHECK(check([](ExportBudget& b) { b.drawCalls = 1000000; }).ok());
    CHECK(check([](ExportBudget& b) { b.drawCalls = 0; }).code == ErrorCode::InvalidValue);
    CHECK(check([](ExportBudget& b) { b.drawCalls = 1000001; }).code == ErrorCode::InvalidValue);
    CHECK(check([](ExportBudget& b) { b.textureMemory = kMinTextureMemoryBudget; }).ok());
    CHECK(check([](ExportBudget& b) { b.textureMemory = kMinTextureMemoryBudget - 1; }).code == ErrorCode::InvalidValue);
    CHECK(check([](ExportBudget& b) { b.textureMemory = kMaxTextureMemoryBudget + 1; }).code == ErrorCode::InvalidValue);
    CHECK(check([](ExportBudget& b) { b.lights = 0; }).ok());
    CHECK(check([](ExportBudget& b) { b.lights = -1; }).code == ErrorCode::InvalidValue);
    CHECK(check([](ExportBudget& b) { b.lights = 8; b.shadowLights = 8; }).ok());
    CHECK(check([](ExportBudget& b) { b.lights = 8; b.shadowLights = 9; }).code == ErrorCode::InvalidValue);
    CHECK(check([](ExportBudget& b) { b.shadowLights = 9; }).ok());
}

TEST_CASE("performanceFloorNames lists the plan's floors in order", "[core][performance]")
{
    Plan plan;
    Floor a;
    a.id = "f1";
    a.name = "Ground";
    Floor b;
    b.id = "f2";
    plan.floors = {a, b};
    const std::vector<PerformanceFloorName> names = performanceFloorNames(plan);
    REQUIRE(names.size() == 2);
    CHECK(names[0].name == "Ground");
    CHECK(names[1].name == "f2");
}

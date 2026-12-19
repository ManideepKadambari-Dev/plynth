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

namespace {

// A library asset mesh with two slots, 800 triangles and one picture, placed once on f1 and once on f2.
ExportPartsMesh libraryMesh()
{
    ExportPartsMesh m;
    m.mesh = "SofaGrey";
    m.asset = "sofa_grey";
    m.slotCount = 2;
    m.triangles = 800;
    m.textures = {{"sofa_base", 4000}};
    m.floors = {"f1", "f2"};
    return m;
}

}





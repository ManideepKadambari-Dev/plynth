#include "BuildFixtures.h"
#include "CatalogSupport.h"
#include "FakeBlender.h"
#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/Blender.h>
#include <plynth/core/Build.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/EditSession.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/Generators.h>
#include <plynth/core/LicenseReport.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using Catch::Approx;
namespace fs = std::filesystem;

namespace {


// Seconds since 1970 now.
long long epochNow()
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

// Checks a report file against the report schema.
std::string reportProblem(const fs::path& file)
{
    return plynth::test::schemaProblem("build-report.schema.json", nlohmann::json::parse(plynth::test::readTextFile(file)));
}

}














TEST_CASE("readBuildReport says not_found and bad_file", "[core][build][run]") {
    plynth::test::TempDir tmp("build-read-bad");
    REQUIRE(readBuildReport(tmp.path()).status.code == ErrorCode::NotFound);
    fs::create_directories(tmp.path() / "build");
    std::ofstream(tmp.path() / "build" / "build.json") << "{not json";
    REQUIRE(readBuildReport(tmp.path()).status.code == ErrorCode::BadFile);
    std::ofstream(tmp.path() / "build" / "build.json", std::ios::trunc) << R"({"format":"plynth-build-report","version":1})";
    const BuildReportRead missing = readBuildReport(tmp.path());
    REQUIRE(missing.status.code == ErrorCode::BadFile);
}


TEST_CASE("planFingerprint changes when the plan or settings change", "[core][build]") {
    const Project a = buildProject();
    Project b = buildProject();
    const std::string print = planFingerprint(a);
    REQUIRE(print.size() == 16);
    REQUIRE(print == planFingerprint(b));
    b.plan.floors[0].points[0].x += 0.01;
    REQUIRE(planFingerprint(b) != print);
    Project c = buildProject();
    c.settings.gridSize = 0.25;
    REQUIRE(planFingerprint(c) != print);
}

namespace {

// The hash of the plan and the settings exactly as they are written, export mode and all.
std::string writtenHash(const Project& project)
{
    const std::string text = planToJson(project.plan).dump() + "\n" + settingsToJson(project.settings).dump();
    std::uint64_t hash = 14695981039346656037ULL;
    for (const char c : text) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 1099511628211ULL;
    }
    char out[17];
    std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(hash));
    return out;
}

}

TEST_CASE("planFingerprint ignores the export mode and hashes a single project as it is written", "[core][build][settings]") {
    Project single = buildProject();
    Project grouped = buildProject();
    grouped.settings.exportMode = ExportMode::Grouped;
    REQUIRE(planFingerprint(grouped) == planFingerprint(single));
    REQUIRE(planFingerprint(single) == writtenHash(single));
}



namespace {

// A project for the Blender build tests: two rooms side by side with a divider wall, one curved wall, one
// rounded corner, one opening of each built in shape and a door on the curved wall. No items.
Project blenderFixtureProject()
{
    Project project = makeNewProject();
    project.settings.name = "Fixture";
    clearMaterialDefaults(project);
    Floor f;
    f.id = "f1";
    f.name = "Floor 1";
    f.points = {{"p1", 0.0, 0.0, 0.6}, {"p2", 4.0, 0.0, 0.0}, {"p3", 8.0, 0.0, 0.0},
                {"p4", 8.0, 4.0, 0.0}, {"p5", 4.0, 4.0, 0.0}, {"p6", 0.0, 4.0, 0.0}};
    const char* ends[7][2] = {{"p1", "p2"}, {"p2", "p3"}, {"p3", "p4"}, {"p4", "p5"}, {"p5", "p6"}, {"p6", "p1"}, {"p2", "p5"}};
    for (int i = 0; i < 7; ++i) {
        Wall w;
        w.id = "w" + std::to_string(i + 1);
        w.from = ends[i][0];
        w.to = ends[i][1];
        w.thickness = 0.2;
        if (w.id == "w3") w.bulge = -0.5;
        f.walls.push_back(w);
    }
    Room left;
    left.id = "r1";
    left.type = "living";
    left.walls = {"w1", "w7", "w5", "w6"};
    Room right;
    right.id = "r2";
    right.type = "bedroom";
    right.walls = {"w2", "w3", "w4", "w7"};
    f.rooms = {left, right};

    const auto opening = [&](const std::string& id, const std::string& wall, double offset, OpeningType type,
                             const std::string& shape, double width, double height, double sill) {
        Opening o;
        o.id = id;
        o.wall = wall;
        o.offset = offset;
        o.type = type;
        o.shape = shape;
        o.width = width;
        o.height = height;
        o.sill = sill;
        f.openings.push_back(o);
    };
    opening("o1", "w1", 2.0, OpeningType::Door, "rectangle", 0.9, 2.1, 0.0);
    opening("o2", "w5", 2.0, OpeningType::Window, "round_arch", 1.0, 1.4, 0.9);
    opening("o3", "w6", 2.0, OpeningType::Window, "flat_arch", 1.2, 1.2, 0.9);
    opening("o4", "w4", 2.0, OpeningType::Plain, "pointed_arch", 1.0, 2.0, 0.0);
    opening("o5", "w2", 2.0, OpeningType::Window, "circle", 1.0, 1.0, 1.0);
    opening("o6", "w3", 2.1, OpeningType::Door, "rectangle", 0.9, 2.1, 0.0);
    opening("o7", "w7", 2.0, OpeningType::Door, "rectangle", 0.9, 2.1, 0.0);
    project.plan.floors[0] = f;
    return project;
}


}






TEST_CASE("readBuiltMaterials reads a library material with an opacity map", "[core][build][materials]") {
    plynth::test::TempDir tmp("built-materials-blend");
    fs::create_directories(tmp.path() / "build");
    nlohmann::json json = {{"format", "plynth-build-materials"},
                           {"version", 1},
                           {"materials",
                            {{{"name", "clear_glass"},
                              {"material", "clear_glass"},
                              {"surface", nullptr},
                              {"maps",
                               {{"base_color", "D:/Lib/a.png"},
                                {"normal", "D:/Lib/b.png"},
                                {"roughness", "D:/Lib/c.png"},
                                {"metallic", "D:/Lib/d.png"},
                                {"opacity", "D:/Lib/e.png"},
                                {"occlusion", nullptr}}},
                              {"alpha_mode", "blend"}}}},
                           {"objects", {{{"name", "SM_f1_Walls"}, {"slots", {"clear_glass"}}}}}};
    std::ofstream(tmp.path() / "build" / "materials.json") << json.dump(2);
    REQUIRE(plynth::test::schemaProblem("build-materials.schema.json", json).empty());
    const BuiltMaterialsRead read = readBuiltMaterials(tmp.path());
    plynth::test::requireOk(read.status);
    REQUIRE(read.materials[0].material == "clear_glass");
    REQUIRE(read.materials[0].surface.empty());
    REQUIRE(read.materials[0].opacity == fs::path("D:/Lib/e.png"));
    REQUIRE(read.materials[0].alphaMode == AlphaMode::Blend);
    REQUIRE(read.materials[0].source == SourceSurface{});

    // An asset's material carries what its model file said about its sides and alpha.
    json["materials"][0]["two_sided"] = true;
    json["materials"][0]["alpha_source"] = "mask";
    json["materials"][0]["alpha_cutoff"] = 0.3;
    std::ofstream(tmp.path() / "build" / "materials.json") << json.dump(2);
    REQUIRE(plynth::test::schemaProblem("build-materials.schema.json", json).empty());
    const BuiltMaterialsRead sided = readBuiltMaterials(tmp.path());
    plynth::test::requireOk(sided.status);
    REQUIRE(sided.materials[0].source == SourceSurface{true, "mask", 0.3});
    REQUIRE(sided.materials[0].sourceName.empty());

    // An asset's material keeps its own name, number and all (issue 284).
    json["materials"][0]["asset"] = "planter_concrete_long";
    json["materials"][0]["source_name"] = "flowerBox.001";
    std::ofstream(tmp.path() / "build" / "materials.json") << json.dump(2);
    REQUIRE(plynth::test::schemaProblem("build-materials.schema.json", json).empty());
    const BuiltMaterialsRead named = readBuiltMaterials(tmp.path());
    plynth::test::requireOk(named.status);
    REQUIRE(named.materials[0].sourceName == "flowerBox.001");
    json["materials"][0].erase("asset");
    json["materials"][0].erase("source_name");
    json["materials"][0]["alpha_source"] = "clip";
    std::ofstream(tmp.path() / "build" / "materials.json") << json.dump(2);
    REQUIRE(readBuiltMaterials(tmp.path()).status.code == ErrorCode::BadFile);
}


TEST_CASE("problemPosition finds a stair and a roof section entry", "[core][build]") {
    Plan plan = makeEmptyPlan();
    plan.floors.push_back(Floor{.id = "f2", .name = "Upper"});
    Stair stair;
    stair.id = "s1";
    stair.x = 1.5;
    stair.y = 2.5;
    plan.floors[0].stairs.push_back(stair);
    RoofSection entry;
    entry.id = "rf1";
    entry.floor = "f2";
    entry.x = 3.0;
    entry.y = 4.0;
    plan.roofSections.push_back(entry);
    BuildProblem p;
    p.object = "s1";
    REQUIRE(problemPosition(plan, p) == Vec2{1.5, 2.5});
    p.object = "rf1";
    REQUIRE(problemPosition(plan, p) == Vec2{3.0, 4.0});
}


TEST_CASE("readBuiltMaterials reads the asset of a furniture material", "[core][build][materials]") {
    plynth::test::TempDir tmp("built-materials-asset");
    fs::create_directories(tmp.path() / "build");
    fs::copy_file(fs::path(PLYNTH_TEST_DATA_DIR) / "build" / "materials-asset.json", tmp.path() / "build" / "materials.json");
    REQUIRE(plynth::test::schemaProblem("build-materials.schema.json",
                                        nlohmann::json::parse(plynth::test::readTextFile(tmp.path() / "build" / "materials.json")))
                .empty());
    const BuiltMaterialsRead read = readBuiltMaterials(tmp.path());
    plynth::test::requireOk(read.status);
    REQUIRE(read.materials.size() == 2);
    REQUIRE(read.materials[0].asset.empty());
    REQUIRE(read.materials[0].material == "white_paint");
    REQUIRE(read.materials[1].asset == "sofa");
    REQUIRE(read.materials[1].name == "Glass.001");
    REQUIRE(read.materials[1].material.empty());
    REQUIRE(read.materials[1].surface.empty());
    REQUIRE(read.materials[1].alphaMode == AlphaMode::Blend);
}

namespace {

// Writes a plain generator file into the library.
void writeTestGenerator(const fs::path& folder, const std::string& id)
{
    fs::create_directories(folder);
    std::ofstream(folder / (id + ".py"), std::ios::binary)
        << "\"\"\"plynth-generator\n"
        << R"({"format": "plynth-generator", "version": 1, "name": "Test part", "description": "A part for tests.", )"
        << R"("size": {"width": 0.5, "depth": 0.5, "height": 1.0}, )"
        << R"("params": [{"id": "amount", "label": "Amount", "type": "number", "default": 1.0}]})"
        << "\n\"\"\"\n\ndef generate(gen):\n    return []\n";
}

// Places one item of a library generator on the first floor.
void placeGenerator(BuildRequest& request, const std::string& generator, const std::string& id)
{
    const GeneratorLibrary library = loadGeneratorFolder(request.library->generators);
    const GeneratorInfo* info = library.find(generator);
    REQUIRE(info != nullptr);
    const GeneratorPlacement placed = makeGeneratorUse(*info, defaultGeneratorParams(*info, 3.0));
    plynth::test::requireOk(placed.status);
    Item item = buildItem(id, "", 1.0, 1.0, placed.size);
    item.generator = placed.use;
    request.project.plan.floors[0].items.push_back(item);
}

// The tasks of the jobs the fake Blender was given, in order.
std::vector<std::string> fakeTasks(const BuildRequest& request)
{
    std::vector<std::string> tasks;
    std::ifstream in(request.blender.executable.parent_path() / "fake_jobs.log", std::ios::binary);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty()) tasks.push_back(nlohmann::json::parse(line).at("task").get<std::string>());
    }
    return tasks;
}

}

TEST_CASE("problemPosition finds the object on the plan", "[core][build]") {
    const Project project = buildProject();
    const auto at = [&](const std::string& object) {
        BuildProblem p;
        p.object = object;
        p.floor = "f1";
        return problemPosition(project.plan, p);
    };
    const auto point = at("p2");
    REQUIRE(point);
    REQUIRE(point->x == Approx(4.0));
    REQUIRE(point->y == Approx(0.0));
    const auto wall = at("w1");
    REQUIRE(wall);
    REQUIRE(wall->x == Approx(2.0));
    REQUIRE(wall->y == Approx(0.0));
    const auto opening = at("o1");
    REQUIRE(opening);
    REQUIRE(opening->x == Approx(2.0));
    REQUIRE(opening->y == Approx(0.0));
    const auto room = at("r1");
    REQUIRE(room);
    REQUIRE(room->x == Approx(2.0).margin(0.6));
    REQUIRE(room->y == Approx(2.0).margin(0.6));
    const auto item = at("i1");
    REQUIRE(item);
    REQUIRE(item->x == Approx(2.0));
    REQUIRE(item->y == Approx(2.5));
    const auto open = at("r2");
    REQUIRE(open);

    REQUIRE_FALSE(at(""));
    REQUIRE_FALSE(at("w99"));
}

TEST_CASE("a report written by milestone 9 reads with the new counts at 0", "[core][build][collision]") {
    plynth::test::TempDir tmp("build-report-m9");
    fs::create_directories(tmp.path() / "build");
    fs::copy_file(fs::path(PLYNTH_TEST_DATA_DIR) / "build" / "build-m9.json", tmp.path() / "build" / "build.json");
    REQUIRE(plynth::test::schemaProblem("build-report.schema.json",
                                        nlohmann::json::parse(plynth::test::readTextFile(tmp.path() / "build" / "build.json")))
                .empty());
    const BuildReportRead read = readBuildReport(tmp.path());
    plynth::test::requireOk(read.status);
    REQUIRE(read.report.counts.materials == 3);
    REQUIRE(read.report.counts.slabs == 0);
    REQUIRE(read.report.counts.stairs == 0);
    REQUIRE(read.report.counts.roofs == 0);
    REQUIRE(read.report.counts.collision == 0);
}

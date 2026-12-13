#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/Build.h>
#include <plynth/core/ExportJob.h>
#include <plynth/core/ProjectFiles.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using Catch::Approx;
namespace fs = std::filesystem;

namespace {

// The path of an export test data file.
fs::path dataFile(const std::string& name)
{
    return fs::path(PLYNTH_TEST_DATA_DIR) / "export" / name;
}

// A data file as ordered JSON.
Json readData(const std::string& name)
{
    return Json::parse(plynth::test::readTextFile(dataFile(name)));
}

// Checks a job against the job schema.
std::string jobProblem(const Json& job)
{
    return plynth::test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
}

// Checks a result against the result schema.
std::string resultProblem(const Json& result)
{
    return plynth::test::schemaProblem("blender-result.schema.json", nlohmann::json::parse(result.dump()));
}

// The built materials of the fixture, read the way the export reads them.
std::vector<BuiltMaterial> fixtureMaterials(const TempDir& tmp)
{
    fs::create_directories(tmp.path() / "build");
    fs::copy_file(dataFile("materials.json"), tmp.path() / "build" / "materials.json", fs::copy_options::overwrite_existing);
    const BuiltMaterialsRead read = readBuiltMaterials(tmp.path());
    requireOk(read.status);
    return read.materials;
}

}

TEST_CASE("export profile names round trip", "[core][export][profile]") {
    for (const ExportProfile profile : {ExportProfile::Plain, ExportProfile::Unreal}) {
        REQUIRE(exportProfileFromName(exportProfileName(profile)) == profile);
    }
    REQUIRE(exportProfileName(ExportProfile::Plain) == "plain");
    REQUIRE(exportProfileName(ExportProfile::Unreal) == "unreal");
    REQUIRE_FALSE(exportProfileFromName("Unreal"));
    REQUIRE_FALSE(exportProfileFromName(""));
    REQUIRE(ExportSettings{}.profile == ExportProfile::Plain);
}

TEST_CASE("a plain job has kit null and an unreal job carries the kit", "[core][export][schema][profile]") {
    TempDir tmp("exportjob-profile");
    Project project = squareProjectWithWalls();
    project.settings.name = "Flat";
    const ModularKit kit = modularKit(project, makeBuildPlan(project, BuildAssetSource{}));
    REQUIRE_FALSE(kit.pieces.empty());
    ExportGroup group;
    group.id = "building";
    group.file = "Flat.fbx";

    ExportSettings settings;
    const Json plainJob = makeExportJob(project, {group}, {}, ExportBuildState{}, settings, tmp.path(), tmp.path() / "s", "export-1a2b3c4d",
                                        tmp.path() / "r.json", &kit);
    INFO(jobProblem(plainJob));
    REQUIRE(jobProblem(plainJob).empty());
    REQUIRE(plainJob["params"]["profile"] == "plain");
    REQUIRE(plainJob["params"]["kit"].is_null());

    settings.profile = ExportProfile::Unreal;
    const Json unrealJob = makeExportJob(project, {group}, {}, ExportBuildState{}, settings, tmp.path(), tmp.path() / "s", "export-1a2b3c4d",
                                         tmp.path() / "r.json", &kit);
    INFO(jobProblem(unrealJob));
    REQUIRE(jobProblem(unrealJob).empty());
    REQUIRE(unrealJob["params"]["profile"] == "unreal");
    REQUIRE(unrealJob["params"]["kit"].is_object());
    REQUIRE(unrealJob["params"]["kit"]["file"] == "Flat_Kit.fbx");
    REQUIRE(unrealJob["params"]["kit"]["pieces"].size() == kit.pieces.size());
    REQUIRE(unrealJob["params"]["kit"]["covers"] == Json::array({"walls"}));
    // Each placement names the build slots its piece shows, for the worker to join it into the shell (mergeParts).
    REQUIRE(unrealJob["params"]["kit"]["placements"].size() == kit.placements.size());
    for (std::size_t i = 0; i < kit.placements.size(); ++i) {
        const Json& placed = unrealJob["params"]["kit"]["placements"][i];
        if (kit.placements[i].slotNames.empty()) CHECK_FALSE(placed.contains("slots"));
        else CHECK(placed["slots"] == Json(kit.placements[i].slotNames));
    }

    // An unreal job without a kit has kit null too.
    const Json noKit = makeExportJob(project, {group}, {}, ExportBuildState{}, settings, tmp.path(), tmp.path() / "s", "export-1a2b3c4d",
                                     tmp.path() / "r.json");
    REQUIRE(noKit["params"]["kit"].is_null());

    // The job schema wants the profile.
    nlohmann::json missing = nlohmann::json::parse(plainJob.dump());
    missing["params"].erase("profile");
    REQUIRE_FALSE(plynth::test::schemaProblem("blender-job.schema.json", missing).empty());
    missing["params"]["profile"] = "unity";
    REQUIRE_FALSE(plynth::test::schemaProblem("blender-job.schema.json", missing).empty());
}

TEST_CASE("quality status and phase names round trip", "[core][export]") {
    for (const QualityStatus s : {QualityStatus::Pass, QualityStatus::Warning, QualityStatus::Fail, QualityStatus::Skipped}) {
        REQUIRE(qualityStatusFromName(qualityStatusName(s)) == s);
    }
    REQUIRE(qualityStatusName(QualityStatus::Fail) == "fail");
    REQUIRE_FALSE(qualityStatusFromName("maybe"));
    REQUIRE(qualityPhaseFromName("scene") == QualityPhase::Scene);
    REQUIRE(qualityPhaseFromName("file") == QualityPhase::File);
    REQUIRE(qualityPhaseName(QualityPhase::File) == "file");
    REQUIRE_FALSE(qualityPhaseFromName("later"));
}

TEST_CASE("expectedWallBounds of the square room", "[core][export]") {
    const std::optional<ExportBounds> bounds = expectedWallBounds(squareProjectWithWalls());
    REQUIRE(bounds);
    REQUIRE(bounds->min.x == Approx(-0.1));
    REQUIRE(bounds->min.y == Approx(-4.1));
    REQUIRE(bounds->min.z == Approx(0.0));
    REQUIRE(bounds->max.x == Approx(4.1));
    REQUIRE(bounds->max.y == Approx(0.1));
    REQUIRE(bounds->max.z == Approx(3.0));
    REQUIRE_FALSE(expectedWallBounds(makeNewProject()));
}

TEST_CASE("expectedWallBounds follows the floor elevation", "[core][export]") {
    Project project = squareProjectWithWalls();
    Floor upper = squareFloorWithWalls();
    upper.id = "f2";
    upper.name = "Floor 2";
    project.plan.floors.push_back(upper);
    const std::optional<ExportBounds> bounds = expectedWallBounds(project);
    REQUIRE(bounds);
    REQUIRE(bounds->min.z == Approx(0.0));
    REQUIRE(bounds->max.z > 3.0);
}

TEST_CASE("makeExportJob validates against the job schema", "[core][export][schema]") {
    TempDir tmp("exportjob-valid");
    Project project = squareProjectWithWalls();
    project.settings.name = "Flat";
    std::vector<BuiltMaterial> materials = fixtureMaterials(tmp);
    REQUIRE(materials.size() == 3);

    ExportBuildState build;
    build.reportFound = true;
    build.planChanged = false;
    BuildProblem problem;
    problem.code = "cut_failed";
    problem.severity = BuildSeverity::Error;
    problem.message = "The cut for opening o3 failed.";
    problem.floor = "f1";
    problem.object = "o3";
    problem.step = "openings";
    build.problems.push_back(problem);

    ExportGroup group;
    group.id = "building";
    group.file = "Flat.fbx";
    ExportGroup second;
    second.id = "walls";
    second.file = "Walls.fbx";
    second.kinds = {"wall"};
    second.ids = {"w1", "w2"};
    second.name = "Walls";
    second.members = {{"walls", "f1"}, {"slab", ""}};
    second.rest = true;

    const fs::path staging = tmp.path() / "export" / ".staging";
    const Json job = makeExportJob(project, {group, second}, materials, build, ExportSettings{true, false}, tmp.path(), staging,
                                   "export-1a2b3c4d", tmp.path() / "build" / "export_work" / "result.json");
    INFO(jobProblem(job));
    REQUIRE(jobProblem(job).empty());

    REQUIRE(job["task"] == "export");
    REQUIRE(job["job_id"] == "export-1a2b3c4d");
    const Json& params = job["params"];
    REQUIRE(params["profile"] == "plain");
    REQUIRE(params["project"]["name"] == "Flat");
    REQUIRE(params["project"]["folder"] == pathToUtf8(tmp.path()));
    REQUIRE(params["blend_file"] == pathToUtf8(tmp.path() / "build" / "building.blend"));
    REQUIRE(params["output_folder"] == pathToUtf8(staging));
    REQUIRE(params["textures_folder"] == "Textures");
    REQUIRE(params["groups"].size() == 2);
    REQUIRE(params["groups"][1]["kinds"] == Json::array({"wall"}));
    REQUIRE(params["groups"][1]["ids"] == Json::array({"w1", "w2"}));
    REQUIRE(params["groups"][0].contains("name") == false);
    REQUIRE(params["groups"][0]["members"].empty());
    REQUIRE(params["groups"][0]["rest"] == false);
    REQUIRE(params["groups"][1]["name"] == "Walls");
    REQUIRE(params["groups"][1]["members"][0] == Json{{"kind", "walls"}, {"id", "f1"}});
    REQUIRE(params["groups"][1]["members"][1] == Json{{"kind", "slab"}, {"id", nullptr}});
    REQUIRE(params["groups"][1]["rest"] == true);
    REQUIRE(params["kit"].is_null());
    REQUIRE(params["materials"].size() == 3);
    REQUIRE(params["materials"][0]["name"] == "Living_Floor");
    REQUIRE(params["materials"][0]["maps"]["opacity"].is_null());
    REQUIRE(params["materials"][1]["alpha_mode"] == "blend");
    REQUIRE_FALSE(params["materials"][0].contains("asset"));
    REQUIRE(params["expected_bounds"]["min"][1].get<double>() == Approx(-4.1));
    REQUIRE(params["expected_bounds"]["max"][2].get<double>() == Approx(3.0));
    REQUIRE(params["build"]["report_found"] == true);
    REQUIRE(params["build"]["plan_changed"] == false);
    REQUIRE(params["build"]["problems"].size() == 1);
    REQUIRE(params["build"]["problems"][0]["object"] == "o3");
    REQUIRE(params["limits"]["object_triangles"] == kObjectTriangleWarning);
    REQUIRE(params["limits"]["total_triangles"] == kTotalTriangleWarning);
    REQUIRE(params["limits"]["texel_warning_ratio"].get<double>() == Approx(kTexelWarningRatio));
    REQUIRE(params["limits"]["texel_fail_ratio"].get<double>() == Approx(kTexelFailRatio));
    REQUIRE(params["limits"]["bounds_tolerance"].get<double>() == Approx(kBoundsTolerance));
    REQUIRE(params["force"] == true);
    REQUIRE(params["write"] == false);
}

TEST_CASE("makeExportJob keeps the asset of a furniture material", "[core][export][schema]") {
    TempDir tmp("exportjob-asset");
    BuiltMaterial furniture;
    furniture.name = "Fabric";
    furniture.asset = "sofa";
    furniture.baseColor = tmp.path() / "base.png";
    furniture.normal = tmp.path() / "normal.png";
    furniture.roughness = tmp.path() / "roughness.png";
    furniture.metallic = tmp.path() / "metallic.png";
    ExportGroup group;
    group.id = "building";
    group.file = "Untitled.fbx";
    const Json job = makeExportJob(squareProjectWithWalls(), {group}, {furniture}, ExportBuildState{}, ExportSettings{}, tmp.path(),
                                   tmp.path() / "export" / ".staging", "export-00000003", tmp.path() / "result.json");
    REQUIRE(jobProblem(job).empty());
    REQUIRE(job["params"]["materials"][0]["asset"] == "sofa");
    REQUIRE(job["params"]["materials"][0]["material"].is_null());
}

TEST_CASE("makeExportJob with no walls and no materials validates", "[core][export][schema]") {
    TempDir tmp("exportjob-empty");
    ExportGroup group;
    group.id = "building";
    group.file = "Untitled.fbx";
    const Json job = makeExportJob(makeNewProject(), {group}, {}, ExportBuildState{}, ExportSettings{}, tmp.path(),
                                   tmp.path() / "export" / ".staging", "export-00000002", tmp.path() / "result.json");
    INFO(jobProblem(job));
    REQUIRE(jobProblem(job).empty());
    REQUIRE(job["params"]["expected_bounds"].is_null());
    REQUIRE(job["params"]["materials"].empty());
    REQUIRE(job["params"]["build"]["report_found"] == false);
    REQUIRE(job["params"]["build"]["plan_changed"] == true);
    REQUIRE(job["params"]["force"] == false);
    REQUIRE(job["params"]["write"] == true);
}

TEST_CASE("the materials fixture validates against the built materials schema", "[core][export][schema]") {
    REQUIRE(plynth::test::schemaProblem("build-materials.schema.json", nlohmann::json::parse(readData("materials.json").dump())).empty());
}

TEST_CASE("readExportResult reads a valid result", "[core][export]") {
    const Json result = readData("result-valid.json");
    INFO(resultProblem(result));
    REQUIRE(resultProblem(result).empty());
    const ExportWorkerOutput out = readExportResult(result, "export-00000001");
    requireOk(out.header.status);
    REQUIRE(out.header.blenderVersion == "5.2.0");
    REQUIRE(out.written);
    REQUIRE(out.files.size() == 1);
    REQUIRE(out.files[0] == ExportFileOutput{"building", "Flat.fbx", 40, 18200});
    REQUIRE(out.textures == std::vector<std::string>{"T_OakPlanks_BaseColor.jpg", "T_PaintA_Normal.png"});
    REQUIRE(out.objects == 40);
    REQUIRE(out.triangles == 18200);
    REQUIRE(out.collisionObjects == 31);
    REQUIRE(out.checks.size() == 4);
    REQUIRE(out.checks[0].id == "build_current");
    REQUIRE(out.checks[0].status == QualityStatus::Pass);
    REQUIRE(out.checks[1].status == QualityStatus::Fail);
    REQUIRE(out.checks[1].findings.size() == 2);
    REQUIRE(out.checks[1].findings[0] == QualityFinding{"SM_f1_Walls", "w3", "The name has a space."});
    REQUIRE(out.checks[1].findings[1].object.empty());
    REQUIRE(out.checks[1].findings[1].planId.empty());
    REQUIRE(out.checks[2].status == QualityStatus::Warning);
    REQUIRE(out.checks[3].phase == QualityPhase::File);
    REQUIRE(out.checks[3].status == QualityStatus::Skipped);
    REQUIRE(out.steps.size() == 2);
    REQUIRE(out.steps[1].step == "write_fbx");
    REQUIRE(out.steps[1].ms == 2900);
}

TEST_CASE("readExportResult refuses an unknown status", "[core][export]") {
    const Json result = readData("result-bad-status.json");
    REQUIRE_FALSE(resultProblem(result).empty());
    const ExportWorkerOutput out = readExportResult(result, "export-00000001");
    REQUIRE(out.header.status.code == ErrorCode::BadFile);
    REQUIRE(out.header.status.where == "/output/checks/1/status");
}

TEST_CASE("readExportResult refuses a file name with a folder", "[core][export]") {
    const Json result = readData("result-file-folder.json");
    REQUIRE_FALSE(resultProblem(result).empty());
    const ExportWorkerOutput out = readExportResult(result, "export-00000001");
    REQUIRE(out.header.status.code == ErrorCode::BadFile);
    REQUIRE(out.header.status.where == "/output/files/0/file");
    REQUIRE(out.files.empty());
}

TEST_CASE("readExportResult refuses a texture with a folder, a missing field and another job id", "[core][export]") {
    Json textures = readData("result-valid.json");
    textures["output"]["textures"][0] = "Textures/T_A.png";
    REQUIRE(readExportResult(textures, "export-00000001").header.status.where == "/output/textures/0");

    Json missing = readData("result-valid.json");
    missing["output"].erase("collision_objects");
    const ExportWorkerOutput out = readExportResult(missing, "export-00000001");
    REQUIRE(out.header.status.code == ErrorCode::BadFile);
    REQUIRE(out.header.status.where == "/output/collision_objects");

    REQUIRE(readExportResult(readData("result-valid.json"), "export-other").header.status.code == ErrorCode::BadFile);
}

TEST_CASE("readExportResult of a failed job is blender_failed with the code", "[core][export]") {
    Json result = readData("result-valid.json");
    result["ok"] = false;
    result["error"] = Json{{"code", "no_geometry"}, {"message", "The scene has nothing to export."}};
    result["output"] = nullptr;
    REQUIRE(resultProblem(result).empty());
    const ExportWorkerOutput out = readExportResult(result, "export-00000001");
    REQUIRE(out.header.status.code == ErrorCode::BlenderFailed);
    REQUIRE(out.header.errorCode == "no_geometry");
}

TEST_CASE("readExportResult reads a result with empty groups and a kit", "[core][export]") {
    Json result = readData("result-valid.json");
    REQUIRE(readExportResult(result, "export-00000001").emptyGroups.empty());
    REQUIRE_FALSE(readExportResult(result, "export-00000001").kit.has_value());

    result["output"]["empty_groups"] = Json::array({"furniture_r2"});
    result["output"]["kit"] = Json{{"file", "Flat_Kit.fbx"}, {"pieces", 3}, {"objects", 9}, {"triangles", 1200}};
    INFO(resultProblem(result));
    REQUIRE(resultProblem(result).empty());
    const ExportWorkerOutput out = readExportResult(result, "export-00000001");
    requireOk(out.header.status);
    REQUIRE(out.emptyGroups == std::vector<std::string>{"furniture_r2"});
    REQUIRE(out.kit.has_value());
    REQUIRE(*out.kit == ExportKitOutput{"Flat_Kit.fbx", 3, 9, 1200});
    result["output"]["kit"]["covers"] = Json::array({"walls", "floor"});
    REQUIRE(readExportResult(result, "export-00000001").kit->covers == std::vector<std::string>{"walls", "floor"});
    result["output"]["kit"].erase("covers");
    REQUIRE(readExportResult(result, "export-00000001").kit->merged.empty());
    result["output"]["kit"]["merged_pieces"] = Json::array({"Floor_50x2x50_0076dbf621af"});
    INFO(resultProblem(result));
    REQUIRE(resultProblem(result).empty());
    REQUIRE(readExportResult(result, "export-00000001").kit->merged == std::vector<std::string>{"Floor_50x2x50_0076dbf621af"});
    result["output"]["kit"].erase("merged_pieces");

    result["output"]["kit"] = nullptr;
    REQUIRE_FALSE(readExportResult(result, "export-00000001").kit.has_value());
    result["output"]["kit"] = Json{{"file", "sub/Flat_Kit.fbx"}, {"pieces", 3}, {"objects", 9}, {"triangles", 1200}};
    REQUIRE(readExportResult(result, "export-00000001").header.status.code == ErrorCode::BadFile);
    result["output"]["kit"] = nullptr;
    result["output"]["empty_groups"] = Json::array({7});
    REQUIRE(readExportResult(result, "export-00000001").header.status.code == ErrorCode::BadFile);
}

TEST_CASE("readExportResult reads the file of the moving pieces", "[core][export]") {
    Json result = readData("result-valid.json");
    REQUIRE_FALSE(readExportResult(result, "export-00000001").openings.has_value());
    result["output"]["openings"] = Json{{"file", "Flat_Openings.fbx"}, {"data", "Flat_openings.json"}, {"pieces", 4}, {"triangles", 96}};
    INFO(resultProblem(result));
    REQUIRE(resultProblem(result).empty());
    const ExportWorkerOutput out = readExportResult(result, "export-00000001");
    requireOk(out.header.status);
    REQUIRE(out.openings.has_value());
    REQUIRE(*out.openings == ExportOpeningsOutput{"Flat_Openings.fbx", "Flat_openings.json", 4, 96});

    result["output"]["openings"] = nullptr;
    REQUIRE_FALSE(readExportResult(result, "export-00000001").openings.has_value());
    result["output"]["openings"] = Json{{"file", "sub/Flat_Openings.fbx"}, {"data", "Flat_openings.json"}, {"pieces", 4}, {"triangles", 96}};
    REQUIRE(readExportResult(result, "export-00000001").header.status.code == ErrorCode::BadFile);
}

TEST_CASE("readExportResult reads the outside only version, the split counts and the zone of a mesh", "[core][export]") {
    Json result = readData("result-valid.json");
    REQUIRE_FALSE(readExportResult(result, "export-00000001").exterior.has_value());
    REQUIRE_FALSE(readExportResult(result, "export-00000001").interiorSplit.has_value());
    result["output"]["exterior"] = Json{{"file", "Flat_Exterior.fbx"}, {"data", "Flat_exterior.json"}, {"meshes", 2}, {"triangles", 900}, {"back_planes", 7}};
    result["output"]["interior_split"] = Json{{"inside_faces", 40}, {"outside_faces", 100}, {"inside_triangles", 70}, {"outside_triangles", 200},
                                              {"split_objects", 3}, {"inside_openings", Json::array({"o2", "o5"})}};
    result["output"]["files"][0]["meshes"] = Json::array({Json{{"name", "SM_Flat_f1"}, {"slots", 2}, {"triangles", 900}, {"translucent", false}, {"zone", "outside"}},
                                                          Json{{"name", "SM_Flat_f1_Inside"}, {"slots", 1}, {"triangles", 70}, {"translucent", false}, {"zone", "inside"}}});
    INFO(resultProblem(result));
    REQUIRE(resultProblem(result).empty());
    const ExportWorkerOutput out = readExportResult(result, "export-00000001");
    requireOk(out.header.status);
    REQUIRE(out.exterior.has_value());
    REQUIRE(*out.exterior == ExportExteriorOutput{"Flat_Exterior.fbx", "Flat_exterior.json", 2, 900, 7});
    REQUIRE(out.interiorSplit.has_value());
    CHECK(out.interiorSplit->insideFaces == 40);
    CHECK(out.interiorSplit->outsideTriangles == 200);
    CHECK(out.interiorSplit->splitObjects == 3);
    CHECK(out.interiorSplit->insideOpenings == std::vector<std::string>{"o2", "o5"});
    CHECK(out.files[0].meshes[0].zone == "outside");
    CHECK(out.files[0].meshes[1].zone == "inside");

    Json badZone = result;
    badZone["output"]["files"][0]["meshes"][0]["zone"] = "attic";
    CHECK_FALSE(resultProblem(badZone).empty());
    CHECK(readExportResult(badZone, "export-00000001").header.status.code == ErrorCode::BadFile);
    Json folder = result;
    folder["output"]["exterior"]["file"] = "sub/Flat_Exterior.fbx";
    CHECK(readExportResult(folder, "export-00000001").header.status.code == ErrorCode::BadFile);
    Json none = result;
    none["output"]["exterior"] = nullptr;
    CHECK_FALSE(readExportResult(none, "export-00000001").exterior.has_value());
}

TEST_CASE("a job carries the split and the outside only switches only when they are on", "[core][export][schema]") {
    TempDir tmp("exportjob-zones");
    Project project = squareProjectWithWalls();
    project.settings.name = "Flat";
    ExportGroup group;
    group.id = "building";
    group.file = "Flat.fbx";
    ExportSettings settings;
    const Json plain = makeExportJob(project, {group}, {}, ExportBuildState{}, settings, tmp.path(), tmp.path() / "s", "export-1a2b3c4d",
                                     tmp.path() / "r.json");
    REQUIRE_FALSE(plain["params"]["shaping"].contains("split_interior"));
    REQUIRE_FALSE(plain["params"]["shaping"].contains("exterior_only"));

    settings.shaping.splitInterior = true;
    settings.shaping.exteriorOnly = true;
    const Json job = makeExportJob(project, {group}, {}, ExportBuildState{}, settings, tmp.path(), tmp.path() / "s", "export-1a2b3c4d",
                                   tmp.path() / "r.json");
    INFO(jobProblem(job));
    REQUIRE(jobProblem(job).empty());
    REQUIRE(job["params"]["shaping"]["split_interior"] == true);
    REQUIRE(job["params"]["shaping"]["exterior_only"] == true);
}

TEST_CASE("readBuiltMaterials reads the tile size and makeExportJob prefers it", "[core][export]") {
    TempDir tmp("exportjob-tile");
    fs::create_directories(tmp.path() / "build");
    fs::copy_file(dataFile("materials_tile.json"), tmp.path() / "build" / "materials.json", fs::copy_options::overwrite_existing);
    const BuiltMaterialsRead read = readBuiltMaterials(tmp.path());
    requireOk(read.status);
    REQUIRE(read.materials[0].tileSize.has_value());
    REQUIRE(read.materials[0].tileSize->width == Approx(2.0));
    REQUIRE(read.materials[0].tileSize->height == Approx(3.0));
    REQUIRE_FALSE(read.materials[1].tileSize.has_value());

    Project project = squareProjectWithWalls();
    const std::map<std::string, TileSize> library{{"oak_planks", TileSize{1.0, 0.5}}};
    ExportGroup group;
    group.id = "building";
    group.file = "Flat.fbx";
    const Json job = makeExportJob(project, {group}, read.materials, ExportBuildState{}, ExportSettings{}, tmp.path(), tmp.path() / "s", "export-1a2b3c4d",
                                   tmp.path() / "r.json", nullptr, &library);
    REQUIRE(jobProblem(job).empty());
    REQUIRE(job["params"]["materials"][0]["tile_size"] == Json{{"width", 2.0}, {"height", 3.0}});
    REQUIRE_FALSE(job["params"]["materials"][1].contains("tile_size"));

    std::vector<BuiltMaterial> without = read.materials;
    without[0].tileSize.reset();
    const Json fromLibrary = makeExportJob(project, {group}, without, ExportBuildState{}, ExportSettings{}, tmp.path(), tmp.path() / "s",
                                           "export-1a2b3c4d", tmp.path() / "r.json", nullptr, &library);
    REQUIRE(fromLibrary["params"]["materials"][0]["tile_size"] == Json{{"width", 1.0}, {"height", 0.5}});
}

TEST_CASE("readBuiltMaterials refuses a bad tile size", "[core][export]") {
    TempDir tmp("exportjob-bad-tile");
    fs::create_directories(tmp.path() / "build");
    Json file = readData("materials_tile.json");
    file["materials"][0]["tile_size"] = Json{{"width", "wide"}, {"height", 1.0}};
    std::ofstream(tmp.path() / "build" / "materials.json", std::ios::binary) << file.dump(2);
    REQUIRE(readBuiltMaterials(tmp.path()).status.code == ErrorCode::BadFile);
}

TEST_CASE("a plain job shapes hidden faces only and carries the texture budget", "[core][export][schema][budget]") {
    TempDir tmp("exportjob-shaping");
    Project project = squareProjectWithWalls();
    project.settings.name = "Flat";
    Floor upper = squareFloorWithWalls();
    upper.id = "f2";
    upper.name = "Floor 2";
    project.plan.floors.push_back(upper);
    ExportGroup group;
    group.id = "building";
    group.file = "Flat.fbx";

    ExportSettings settings;
    settings.budget.textureSize = 1024;
    settings.budget.smallItemTextureSize = 512;
    const Json job = makeExportJob(project, {group}, {}, ExportBuildState{}, settings, tmp.path(), tmp.path() / "s", "export-1a2b3c4d",
                                   tmp.path() / "r.json");
    INFO(jobProblem(job));
    REQUIRE(jobProblem(job).empty());
    const Json& params = job["params"];
    const Json& shaping = params["shaping"];
    REQUIRE(shaping["remove_hidden_faces"] == true);
    REQUIRE(shaping["instances"] == false);
    REQUIRE(shaping["split_by_floor"] == false);
    REQUIRE(shaping["translucent_apart"] == false);
    REQUIRE_FALSE(shaping.contains("glass_together"));
    REQUIRE_FALSE(shaping.contains("surfaces_apart"));
    REQUIRE_FALSE(shaping.contains("merge_parts"));
    REQUIRE(shaping["max_mesh_slots"] == 0);
    REQUIRE(shaping["pack_orm"] == false);
    REQUIRE(shaping["instances_file"].is_null());
    REQUIRE(shaping["translucent_slots"].empty());
    REQUIRE(shaping["floors"].size() == 2);
    REQUIRE(shaping["floors"][0]["id"] == "f1");
    REQUIRE(shaping["floors"][0]["bottom"].get<double>() == Approx(0.0));
    REQUIRE(shaping["floors"][0]["top"].get<double>() == Approx(project.plan.floors[0].ceilingHeight));
    REQUIRE(shaping["floors"][1]["id"] == "f2");
    REQUIRE(shaping["floors"][1]["bottom"].get<double>() > shaping["floors"][0]["top"].get<double>());
    REQUIRE(params["texture_budget"]["max_size"] == 1024);
    REQUIRE(params["texture_budget"]["small_item_max_size"] == 512);
    REQUIRE(params["texture_budget"]["small_item_size"].get<double>() == Approx(kSmallItemSize));
    REQUIRE(params["limits"]["hidden_face_gap"].get<double>() == Approx(kHiddenFaceGap));
}

TEST_CASE("a shaped job names the instances file and the translucent slots", "[core][export][schema][budget]") {
    TempDir tmp("exportjob-shaped");
    Project project = squareProjectWithWalls();
    project.settings.name = "My Flat";
    ExportGroup group;
    group.id = "building";
    group.file = "My_Flat.fbx";
    ExportSettings settings;
    settings.profile = ExportProfile::Unreal;
    settings.shaping.instances = true;
    settings.shaping.splitByFloor = true;
    settings.shaping.translucentApart = true;
    settings.shaping.glassTogether = true;
    settings.shaping.surfacesApart = true;
    settings.shaping.mergeParts = true;
    settings.shaping.maxMeshSlots = 64;
    settings.shaping.packOrm = true;
    const std::vector<std::string> glass{"Living_Glass", "Glass_o3"};
    const Json job = makeExportJob(project, {group}, {}, ExportBuildState{}, settings, tmp.path(), tmp.path() / "s", "export-1a2b3c4d",
                                   tmp.path() / "r.json", nullptr, nullptr, nullptr, &glass);
    INFO(jobProblem(job));
    REQUIRE(jobProblem(job).empty());
    const Json& shaping = job["params"]["shaping"];
    REQUIRE(shaping["instances"] == true);
    REQUIRE(shaping["instances_file"] == "My_Flat_Instances.fbx");
    REQUIRE(shaping["split_by_floor"] == true);
    REQUIRE(shaping["glass_together"] == true);
    REQUIRE(shaping["surfaces_apart"] == true);
    REQUIRE(shaping["merge_parts"] == true);
    REQUIRE(shaping["max_mesh_slots"] == 64);
    REQUIRE(shaping["pack_orm"] == true);
    REQUIRE(shaping["translucent_slots"] == Json::array({"Living_Glass", "Glass_o3"}));

    for (const char* key : {"shaping", "texture_budget"}) {
        nlohmann::json missing = nlohmann::json::parse(job.dump());
        missing["params"].erase(key);
        REQUIRE_FALSE(plynth::test::schemaProblem("blender-job.schema.json", missing).empty());
    }
    nlohmann::json noGap = nlohmann::json::parse(job.dump());
    noGap["params"]["limits"].erase("hidden_face_gap");
    REQUIRE_FALSE(plynth::test::schemaProblem("blender-job.schema.json", noGap).empty());
    nlohmann::json badSize = nlohmann::json::parse(job.dump());
    badSize["params"]["texture_budget"]["max_size"] = 1000;
    REQUIRE_FALSE(plynth::test::schemaProblem("blender-job.schema.json", badSize).empty());
}

TEST_CASE("the atlas, trim sheet and wear switches are written only when on, and the result's sheets are read", "[core][export][budget][sheets]") {
    TempDir tmp("exportjob-sheets");
    Project project = squareProjectWithWalls();
    ExportGroup group;
    group.id = "building";
    group.file = "Flat.fbx";
    const auto make = [&](const ExportSettings& settings) {
        return makeExportJob(project, {group}, {}, ExportBuildState{}, settings, tmp.path(), tmp.path() / "s", "export-1a2b3c4d",
                             tmp.path() / "r.json");
    };
    const Json off = make(ExportSettings{});
    for (const char* key : {"atlas", "trim_sheet", "bake_wear"}) CHECK_FALSE(off["params"]["shaping"].contains(key));

    ExportSettings on;
    on.shaping.atlas = true;
    on.shaping.trimSheet = true;
    on.shaping.bakeWear = true;
    const Json job = make(on);
    INFO(jobProblem(job));
    REQUIRE(jobProblem(job).empty());
    for (const char* key : {"atlas", "trim_sheet", "bake_wear"}) CHECK(job["params"]["shaping"][key] == true);

    ExportSettings atlasOnly;
    atlasOnly.shaping.atlas = true;
    const Json one = make(atlasOnly);
    CHECK(one["params"]["shaping"]["atlas"] == true);
    CHECK_FALSE(one["params"]["shaping"].contains("trim_sheet"));
    CHECK_FALSE(one["params"]["shaping"].contains("bake_wear"));

    Json result = readData("result-valid.json");
    result["output"]["sheets"] = Json{{"atlas", Json{{"mode", "atlas"}, {"pages", Json::array()}}},
                                      {"bake_wear", Json{{"layer", "Plynth_Shape"}}}};
    INFO(resultProblem(result));
    REQUIRE(resultProblem(result).empty());
    const ExportWorkerOutput out = readExportResult(result, "export-00000001");
    REQUIRE(out.sheets);
    CHECK(out.sheets->contains("atlas"));
    CHECK((*out.sheets)["bake_wear"]["layer"] == "Plynth_Shape");
    CHECK_FALSE(readExportResult(readData("result-valid.json"), "export-00000001").sheets);

    Json wrong = result;
    wrong["output"]["sheets"] = Json::array();
    CHECK_FALSE(resultProblem(wrong).empty());
    Json stray = result;
    stray["output"]["sheets"]["gloss"] = Json::object();
    CHECK_FALSE(resultProblem(stray).empty());
}

TEST_CASE("readExportResult reads the hash, slot names and collision of a mesh and the meshes without collision", "[core][export][assembly]") {
    Json result = readData("result-valid.json");
    Json& output = result["output"];
    const std::string hash(40, 'a');
    output["files"][0]["meshes"] = Json::array({Json{{"name", "SM_Flat_f1"}, {"slots", 2}, {"triangles", 900}, {"translucent", false}, {"hash", hash},
                                                     {"slot_names", Json::array({"Wall_Outside", "Wall_Inside"})}, {"collision", "ucx"}},
                                                Json{{"name", "SM_Flat_Cup_cccccc"}, {"slots", 1}, {"triangles", 12}, {"translucent", false},
                                                     {"collision", "none"}}});
    output["no_collision"] = Json::array({"SM_Flat_Cup_cccccc"});
    INFO(resultProblem(result));
    REQUIRE(resultProblem(result).empty());

    const ExportWorkerOutput out = readExportResult(result, "export-00000001");
    requireOk(out.header.status);
    REQUIRE(out.files[0].meshes.size() == 2);
    CHECK(out.files[0].meshes[0].hash == hash);
    CHECK(out.files[0].meshes[0].slotNames == std::vector<std::string>{"Wall_Outside", "Wall_Inside"});
    CHECK(out.files[0].meshes[0].collision == "ucx");
    CHECK(out.files[0].meshes[1].collision == "none");
    CHECK(out.files[0].meshes[1].slotNames.empty());
    CHECK(out.noCollision == std::vector<std::string>{"SM_Flat_Cup_cccccc"});

    Json badWord = result;
    badWord["output"]["files"][0]["meshes"][0]["collision"] = "sphere";
    CHECK_FALSE(resultProblem(badWord).empty());
    CHECK(readExportResult(badWord, "export-00000001").header.status.code == ErrorCode::BadFile);
    Json badNames = result;
    badNames["output"]["files"][0]["meshes"][0]["slot_names"] = Json::array({1});
    CHECK(readExportResult(badNames, "export-00000001").header.status.code == ErrorCode::BadFile);

    const ExportWorkerOutput old = readExportResult(readData("result-valid.json"), "export-00000001");
    CHECK(old.noCollision.empty());
}

TEST_CASE("readExportResult reads slots, meshes, texture files, items, instances and hidden faces", "[core][export][budget]") {
    Json result = readData("result-valid.json");
    Json& output = result["output"];
    output["files"][0]["slots"] = 70;
    output["files"][0]["meshes"] = Json::array({Json{{"name", "SM_Flat_f1"}, {"slots", 61}, {"triangles", 9000}, {"translucent", false}},
                                                Json{{"name", "SM_Flat_f1_Glass"}, {"slots", 9}, {"triangles", 100}, {"translucent", true}}});
    output["texture_files"] = Json::array({Json{{"file", "T_OakPlanks_BaseColor.jpg"},
                                                {"width", 2048},
                                                {"height", 2048},
                                                {"source_width", 4096},
                                                {"source_height", 4096},
                                                {"bytes", 2400000},
                                                {"packed", Json::array()}},
                                           Json{{"file", "T_OakPlanks_Metallic.png"},
                                                {"width", 4},
                                                {"height", 4},
                                                {"source_width", 2048},
                                                {"source_height", 2048},
                                                {"bytes", 80},
                                                {"packed", Json::array()},
                                                {"constant", true},
                                                {"value", true}}});
    output["items"] = Json::array({Json{{"name", "chair_oak"}, {"kind", "asset"}, {"placed", 12}, {"instanced", true}, {"small", false}, {"triangles", 3400}}});
    const Json moved = Json::array({1, 0, 0, 2, 0, 1, 0, 3, 0, 0, 1, 0, 0, 0, 0, 1});
    const Json identity = Json::array({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});
    const Json placements = Json::array({Json{{"id", "i3"}, {"group", "furniture_r4"}, {"matrix", moved}},
                                         Json{{"id", ""}, {"group", "building"}, {"matrix", identity}}});
    const Json chair{{"name", "SM_ChairOak"}, {"slots", 2},         {"triangles", 3400}, {"translucent", false},
                     {"asset", "chair_oak"},  {"kind", "item"},     {"mirrored", false}, {"placements", placements}};
    output["instances"] = Json{{"file", "Flat_Instances.fbx"}, {"objects", 2}, {"triangles", 3400}, {"meshes", Json::array({chair})}};
    output["hidden_faces_removed"] = 1340;
    output["hidden_triangles_removed"] = 2100;
    INFO(resultProblem(result));
    REQUIRE(resultProblem(result).empty());

    const ExportWorkerOutput out = readExportResult(result, "export-00000001");
    requireOk(out.header.status);
    REQUIRE(out.files[0].slotCount == 70);
    REQUIRE(out.files[0].meshes.size() == 2);
    REQUIRE(out.files[0].meshes[1] == ExportMeshOutput{"SM_Flat_f1_Glass", 9, 100, true});
    REQUIRE(out.textureFiles.size() == 2);
    REQUIRE(out.textureFiles[0].sourceWidth == 4096);
    REQUIRE(out.textureFiles[0].bytes == 2400000);
    REQUIRE_FALSE(out.textureFiles[0].value);
    REQUIRE(out.textureFiles[1].constant);
    REQUIRE(out.textureFiles[1].value);
    REQUIRE(out.items.size() == 1);
    REQUIRE(out.items[0] == ExportItemOutput{"chair_oak", "asset", 12, true, false, 3400});
    REQUIRE(out.instances);
    REQUIRE(out.instances->file == "Flat_Instances.fbx");
    REQUIRE(out.instances->meshes.size() == 1);
    REQUIRE(out.instances->meshes[0].placements.size() == 2);
    REQUIRE(out.instances->meshes[0].placements[0].matrix[7] == 3.0);
    REQUIRE(out.instances->meshes[0].placements[1].id.empty());
    REQUIRE(out.hiddenFacesRemoved == 1340);
    REQUIRE(out.hiddenTrianglesRemoved == 2100);

    const ExportWorkerOutput old = readExportResult(readData("result-valid.json"), "export-00000001");
    REQUIRE(old.textureFiles.empty());
    REQUIRE(old.items.empty());
    REQUIRE_FALSE(old.instances);
    REQUIRE(old.hiddenFacesRemoved == 0);
    REQUIRE(old.hiddenTrianglesRemoved == 0);
    REQUIRE(old.files[0].meshes.empty());

    Json none = result;
    none["output"]["instances"] = nullptr;
    REQUIRE(resultProblem(none).empty());
    REQUIRE_FALSE(readExportResult(none, "export-00000001").instances);
    Json bad = result;
    bad["output"]["instances"]["meshes"][0]["placements"][0]["matrix"].erase(15);
    REQUIRE_FALSE(resultProblem(bad).empty());
    REQUIRE(readExportResult(bad, "export-00000001").header.status.code == ErrorCode::BadFile);
}

TEST_CASE("the export result's performance facts are read", "[core][exportjob][performance]")
{
    Json result = readData("result-valid.json");
    Json& output = result["output"];
    output["files"][0]["meshes"] = Json::array({Json{{"name", "SM_Flat_f1"}, {"slots", 2}, {"triangles", 900}, {"translucent", false},
                                                     {"floor", "f1"}, {"materials", Json::array({"Brick", "Oak"})}},
                                                Json{{"name", "SM_Joined"}, {"slots", 3}, {"triangles", 30}, {"translucent", false},
                                                     {"floor", ""}, {"floor_triangles", Json{{"f1", 10}, {"f2", 20}}},
                                                     {"materials", Json::array({"Brick"})}}});
    output["lights"] = Json::array({Json{{"name", "Light_f1_l1"}, {"floor", "f1"}, {"kind", "point"}, {"shadow", true}}});
    output["parts"] = Json{{"file", "Flat_parts.json"},
                           {"placements", 2},
                           {"assets", Json::array()},
                           {"meshes", Json::array({Json{{"mesh", "SofaGrey"}, {"asset", "sofa_grey"}, {"variant", ""}, {"slots", 2},
                                                        {"triangles", 800},
                                                        {"textures", Json::array({Json{{"key", "sofa_base"}, {"memory", 4000}}})},
                                                        {"textures_unknown", false},
                                                        {"floors", Json::array({"f1", ""})}}})}};
    output["kit"] = Json{{"file", "Flat_Kit.fbx"}, {"pieces", 1}, {"objects", 2}, {"triangles", 10},
                         {"meshes", Json::array({Json{{"name", "SM_Kit_Wall"}, {"slots", 1}, {"triangles", 10}, {"translucent", false},
                                                      {"floor", ""}, {"materials", Json::array({"Brick"})}}})}};
    INFO(resultProblem(result));
    REQUIRE(resultProblem(result).empty());

    const ExportWorkerOutput out = readExportResult(result, "export-00000001");
    requireOk(out.header.status);
    const ExportMeshOutput& first = out.files[0].meshes[0];
    CHECK(first.floor == "f1");
    CHECK(first.materials == std::vector<std::string>{"Brick", "Oak"});
    CHECK(out.files[0].meshes[1].floorTriangles == std::map<std::string, long long>{{"f1", 10}, {"f2", 20}});
    REQUIRE(out.lights.size() == 1);
    CHECK(out.lights[0] == ExportLightOutput{"Light_f1_l1", "f1", "point", true});
    REQUIRE(out.parts.has_value());
    REQUIRE(out.parts->meshes.size() == 1);
    CHECK(out.parts->meshes[0].triangles == 800);
    CHECK(out.parts->meshes[0].textures[0].memory == 4000);
    CHECK(out.parts->meshes[0].floors == std::vector<std::string>{"f1", ""});
    REQUIRE(out.kit.has_value());
    REQUIRE(out.kit->meshes.size() == 1);
    CHECK(out.kit->meshes[0].name == "SM_Kit_Wall");
}

TEST_CASE("the fake interiors are asked for only when on, from the rooms or from a folder", "[core][export][looks]") {
    TempDir tmp("exportjob-interiors");
    Project project = squareProjectWithWalls();
    ExportGroup group;
    group.id = "building";
    group.file = "Flat.fbx";
    const auto make = [&](const ExportSettings& settings) {
        return makeExportJob(project, {group}, {}, ExportBuildState{}, settings, tmp.path(), tmp.path() / "s", "export-1a2b3c4d",
                             tmp.path() / "r.json");
    };
    CHECK_FALSE(make(ExportSettings{})["params"]["shaping"].contains("fake_interiors"));

    ExportSettings rooms;
    rooms.shaping.fakeInteriors = true;
    const Json job = make(rooms);
    INFO(jobProblem(job));
    REQUIRE(jobProblem(job).empty());
    CHECK(job["params"]["shaping"]["fake_interiors"]["source"] == "rooms");
    CHECK(job["params"]["shaping"]["fake_interiors"]["folder"].is_null());
    CHECK(job["params"]["shaping"]["fake_interiors"]["cell"] == 1024);

    ExportSettings folder = rooms;
    folder.shaping.fakeInteriorsFolder = "D:/Pictures/Rooms";
    folder.shaping.fakeInteriorsCell = 512;
    const Json picked = make(folder);
    REQUIRE(jobProblem(picked).empty());
    CHECK(picked["params"]["shaping"]["fake_interiors"]["source"] == "folder");
    CHECK(picked["params"]["shaping"]["fake_interiors"]["folder"] == "D:/Pictures/Rooms");
    CHECK(picked["params"]["shaping"]["fake_interiors"]["cell"] == 512);

    Json result = readData("result-valid.json");
    result["output"]["interiors"] = Json{{"rooms", 3}, {"atlas", "Textures/T_Flat_Interiors.png"}, {"columns", 3},
                                         {"rows", 1}, {"room_size", Json::array({4.0, 2.7, 3.5})},
                                         {"file", "Flat_interiors.json"}};
    INFO(resultProblem(result));
    CHECK(resultProblem(result).empty());
    CHECK(readExportResult(result, "export-00000001").header.status.ok());
}

TEST_CASE("a job carries the reuse record only when core has one, and the result's hashes are read", "[core][export][schema][reuse]") {
    TempDir tmp("exportjob-reuse");
    Project project = squareProjectWithWalls();
    project.settings.name = "Flat";
    ExportGroup group;
    group.id = "building";
    group.file = "Flat.fbx";
    const std::string fileHash(40, 'a');
    const std::string pictureHash(40, 'b');
    const auto make = [&](const ExportSettings& settings) {
        return makeExportJob(project, {group}, {}, ExportBuildState{}, settings, tmp.path(), tmp.path() / "s", "export-1a2b3c4d",
                             tmp.path() / "r.json");
    };

    const Json plain = make(ExportSettings{});
    REQUIRE_FALSE(plain["params"].contains("reuse"));

    ExportSettings settings;
    ExportReuse reuse;
    reuse.folder = tmp.path() / "export";
    reuse.files["Flat.fbx"] = fileHash;
    reuse.textures["T_Wall_BaseColor.png"] = pictureHash;
    settings.reuse = reuse;
    const Json job = make(settings);
    INFO(jobProblem(job));
    REQUIRE(jobProblem(job).empty());
    CHECK(job["params"]["reuse"]["folder"] == pathToUtf8(tmp.path() / "export"));
    CHECK(job["params"]["reuse"]["files"]["Flat.fbx"] == fileHash);
    CHECK(job["params"]["reuse"]["textures"]["T_Wall_BaseColor.png"] == pictureHash);

    Json result = readData("result-valid.json");
    result["output"]["files"][0]["hash"] = fileHash;
    result["output"]["files"][0]["reused"] = true;
    result["output"]["texture_files"] = Json::array({Json{{"file", "T_Wall_BaseColor.png"},
                                                          {"width", 4},
                                                          {"height", 4},
                                                          {"source_width", 4},
                                                          {"source_height", 4},
                                                          {"bytes", 80},
                                                          {"packed", Json::array()},
                                                          {"source_hash", pictureHash},
                                                          {"reused", true}}});
    INFO(resultProblem(result));
    REQUIRE(resultProblem(result).empty());
    const ExportWorkerOutput out = readExportResult(result, "export-00000001");
    requireOk(out.header.status);
    CHECK(out.files[0].hash == fileHash);
    CHECK(out.files[0].reused);
    REQUIRE(out.textureFiles.size() == 1);
    CHECK(out.textureFiles[0].sourceHash == pictureHash);
    CHECK(out.textureFiles[0].reused);

    const ExportWorkerOutput old = readExportResult(readData("result-valid.json"), "export-00000001");
    CHECK(old.files[0].hash.empty());
    CHECK_FALSE(old.files[0].reused);

    Json bad = result;
    bad["output"]["files"][0]["hash"] = "not a hash";
    REQUIRE_FALSE(resultProblem(bad).empty());
}

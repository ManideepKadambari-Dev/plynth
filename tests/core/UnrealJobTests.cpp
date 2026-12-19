#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/Build.h>
#include <plynth/core/EngineLink.h>
#include <plynth/core/Exporter.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/UnrealLink.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// Writes a small file, making its folder.
void writeFile(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}

// A project folder as the link leaves it after its prepare step: the unreal export in build/links/unreal/out
// with a texture, a kit, a materials file and the data files.
struct JobFixture {
    JobFixture() : tmp("unreal-job")
    {
        projectFolder = tmp.path() / "My Flat";
        work = linkFolder(projectFolder, kUnrealLinkId);
        out = work / "out";
        writeFile(out / "My_Flat.fbx", "FAKEFBX");
        writeFile(out / "My_Flat_Kit.fbx", "FAKEKIT");
        writeFile(out / "My_Flat_Kit_layout.json",
                  R"({"pieces": [{"id": "Wall_50x300x20_3f9a07", "mesh": "SM_Kit_Wall_50x300x20_3f9a07"}]})");
        writeFile(out / "My_Flat_gameplay.json", "{}");
        writeFile(out / "My_Flat_licenses.json", "{}");
        writeFile(out / "Textures" / "T_OakPlanks_BaseColor.png", "PNG");
        writeFile(out / "My_Flat_materials.json", "{}");

        exported.profile = ExportProfile::Unreal;
        exported.exported = true;
        exported.reportFile = out / "export_report.json";
        exported.texturesFolder = out / "Textures";
        exported.materialsFile = out / "My_Flat_materials.json";
        exported.fileOutputs.push_back({"building", "My_Flat.fbx", 12, 144, "My Flat"});
        exported.files.push_back(out / "My_Flat.fbx");
        exported.kit.asked = true;
        exported.kit.written = true;
        exported.kit.file = out / "My_Flat_Kit.fbx";
        exported.kit.layoutFile = out / "My_Flat_Kit_layout.json";
        exported.gameplay.enabled = true;
        exported.gameplay.file = out / "My_Flat_gameplay.json";
        exported.licenses.enabled = true;
        exported.licenses.written = true;
        exported.licenses.jsonFile = out / "My_Flat_licenses.json";

        delivery.projectFolder = projectFolder;
        delivery.project = squareProjectWithWalls();
        delivery.project.settings.name = "My Flat";
        delivery.editor.id = "node-1";
        delivery.editor.target = {"MyGame", "D:/Games/MyGame/", "5.8.0"};
        delivery.exported = &exported;
        delivery.workFolder = work;
        delivery.jobId = "link-3f9a07c1";
    }

    fs::path resultFile() const { return work / "unreal_result.json"; }

    // Writes a file inside the link's output folder.
    void writeOut(const std::string& name, const std::string& text) const { writeFile(out / name, text); }

    // The job made from the delivery, checked against its schema.
    nlohmann::json job(const UnrealJobChecks& checks = {}) const
    {
        const nlohmann::json made = nlohmann::json::parse(makeUnrealJob(delivery, checks, resultFile()).dump());
        INFO(schemaProblem("unreal-job.schema.json", made));
        REQUIRE(schemaProblem("unreal-job.schema.json", made).empty());
        return made;
    }

    TempDir tmp;
    fs::path projectFolder;
    fs::path work;
    fs::path out;
    ExportReport exported;
    EngineDelivery delivery;
};

// A current job turned back into the version 3 form, for the tests of the older schemas.
nlohmann::json asVersion3(nlohmann::json job)
{
    job["version"] = 3;
    job["grouped"] = false;
    job["send"] = "all";
    for (const char* key : {"action", "blueprint", "assembly_file", "world", "changed", "looks", "export_choices", "remove"}) job.erase(key);
    if (job["kit"].is_object()) job["kit"].erase("content_path");
    if (job["checks"].is_object()) job["checks"].erase("perf");
    return job;
}

// A result as the script writes it.
nlohmann::json goodResult()
{
    return nlohmann::json::parse(R"({
        "format": "plynth-unreal-result", "version": 1, "job_id": "link-3f9a07c1", "ok": true, "error": null,
        "engine_version": "5.8.0", "project_name": "MyGame", "content_path": "/Game/Plynth/My_Flat",
        "assets": [{"path": "/Game/Plynth/My_Flat/Meshes/SM_My_Flat", "kind": "static_mesh", "action": "created"}],
        "actors": [{"label": "My_Flat", "asset": "/Game/Plynth/My_Flat/Meshes/SM_My_Flat", "action": "spawned"}],
        "user_slots": [{"mesh": "/Game/Plynth/My_Flat/Meshes/SM_My_Flat", "slot": "Wall_w3_Left",
                        "material": "/Engine/BasicShapes/BasicShapeMaterial", "state": "kept"},
                       {"mesh": "/Game/Plynth/My_Flat/Meshes/SM_My_Flat", "slot": "Wall_w9_Right",
                        "material": "/Game/Mine/M_Brick", "state": "gone"}],
        "checks": [{"id": "scale", "status": "pass", "message": "Right size."}],
        "screenshot": "D:/Shots/flat.png", "ms": 5400})");
}

}

TEST_CASE("the building name is the export stem of the project name", "[core][link][unreal]")
{
    CHECK(unrealBuildingName("My Flat") == "My_Flat");
    CHECK(unrealBuildingName("My Flat 2") == "My_Flat_2");
    CHECK(unrealBuildingName("") == "Building");
    CHECK(unrealBuildingName("Ünï") == exportFileStem("Ünï"));
    CHECK(unrealBuildingName("Ünï") == "n");
    CHECK(unrealBuildingName("Üé ï") == "Building");
}

TEST_CASE("a building named like a shared folder of Content/Plynth gets its own folder", "[core][link][unreal]")
{
    CHECK(unrealBuildingName("Kit") == "Kit_Building");
    CHECK(unrealBuildingName("library") == "library_Building");
    CHECK(unrealBuildingName("SHARED") == "SHARED_Building");
    CHECK(unrealBuildingName("Classes") == "Classes_Building");
    CHECK(unrealBuildingName("Data Layers") == "Data_Layers");
    CHECK(unrealBuildingName("DataLayers") == "DataLayers_Building");
    CHECK(unrealBuildingName("Kitchen") == "Kitchen");
    JobFixture f;
    f.delivery.project.settings.name = "Kit";
    const nlohmann::json job = f.job();
    CHECK(job["building"] == "Kit_Building");
    CHECK(job["content_path"] == "/Game/Plynth/Kit_Building");
}

TEST_CASE("the Unreal job names reuse only when it is off", "[core][link][unreal][reuse]")
{
    JobFixture f;
    CHECK_FALSE(f.job().contains("reuse"));
    f.delivery.reuse = false;
    const nlohmann::json job = f.job();
    REQUIRE(job.contains("reuse"));
    CHECK(job["reuse"] == false);
}

TEST_CASE("the Unreal job carries the Nanite, distance version and light distance switches only when changed", "[core][link][unreal][draw]")
{
    JobFixture f;
    const nlohmann::json plain = f.job();
    for (const char* key : {"nanite", "lods", "light_distance"}) CHECK_FALSE(plain.contains(key));
    f.delivery.options.nanite = false;
    f.delivery.options.lods = false;
    f.delivery.options.lightDistance = 0.0;
    const nlohmann::json job = f.job();
    CHECK(job["nanite"] == false);
    CHECK(job["lods"] == false);
    CHECK(job["light_distance"] == 0.0);
    f.delivery.options.lightDistance = 25.0;
    CHECK(f.job()["light_distance"] == 25.0);
}

TEST_CASE("the Unreal job carries the small props switch only when off", "[core][link][unreal][draw]")
{
    JobFixture f;
    CHECK_FALSE(f.job().contains("cheap_small_props"));
    f.delivery.options.cheapSmallProps = false;
    CHECK(f.job()["cheap_small_props"] == false);
}

TEST_CASE("the Unreal job carries the merge parts switch only when off", "[core][link][unreal][draw]")
{
    JobFixture f;
    CHECK_FALSE(f.job().contains("merge_parts"));
    f.delivery.options.mergeParts = false;
    CHECK(f.job()["merge_parts"] == false);
}

TEST_CASE("the Unreal job carries the openings settings only when changed", "[core][link][unreal][openings]")
{
    JobFixture f;
    const nlohmann::json plain = f.job();
    CHECK_FALSE(plain.contains("openings"));
    CHECK_FALSE(plain.contains("openings_radius"));
    f.delivery.options.openingsNear = false;
    f.delivery.options.openingsRadius = 12.0;
    const nlohmann::json job = f.job();
    CHECK(job["openings"] == "always");
    CHECK(job["openings_radius"] == 12.0);
    CHECK(schemaProblem("unreal-job.schema.json", job).empty());
}

TEST_CASE("the Unreal job carries the cull classes of the project's budget only when the budget is on", "[core][link][unreal][draw]")
{
    JobFixture f;
    const nlohmann::json plain = f.job();
    CHECK_FALSE((plain.contains("export_choices") && plain["export_choices"].contains("cull_classes")));
    f.exported.budget.budget.cull.enabled = true;
    f.exported.budget.budget.cull.distances["tiny"] = 0.0;
    const nlohmann::json job = f.job();
    REQUIRE(job["export_choices"].contains("cull_classes"));
    const nlohmann::json& classes = job["export_choices"]["cull_classes"];
    REQUIRE(classes.size() == 3);
    CHECK(classes[0] == nlohmann::json{{"name", "tiny"}, {"max_side", 0.15}, {"distance", 0.0}});
    CHECK(classes[1] == nlohmann::json{{"name", "small"}, {"max_side", 0.5}, {"distance", 25.0}});
    CHECK(classes[2]["name"] == "medium");
}

TEST_CASE("the Unreal job never gives the farOut version a swap distance of 0", "[core][link][unreal][draw]")
{
    JobFixture f;
    f.writeOut("My_Flat_Far.fbx", "FAKEFAR");
    ExportFarOutput farOut;
    farOut.file = "My_Flat_Far.fbx";
    farOut.texture = "T_My_Flat_Far_BaseColor.png";
    farOut.triangles = 500;
    farOut.distance = 350.0;
    f.exported.budget.farOutput = farOut;
    CHECK(f.job()["export_choices"]["far_proxy"]["distance"] == 350.0);
    f.exported.budget.farOutput->distance = 0.0;
    f.exported.budget.budget.farProxy.distance = 250.0;
    CHECK(f.job()["export_choices"]["far_proxy"]["distance"] == 250.0);
    nlohmann::json zero = f.job();
    zero["export_choices"]["far_proxy"]["distance"] = 0.0;
    CHECK_FALSE(schemaProblem("unreal-job.schema.json", zero).empty());
}

TEST_CASE("the Unreal job carries the quality switches only for a target other than full", "[core][link][unreal][quality]")
{
    JobFixture f;
    CHECK_FALSE(f.job().contains("quality"));
    f.delivery.project.settings.qualityTarget = "future_target";
    CHECK_FALSE(f.job().contains("quality"));
    f.delivery.project.settings.qualityTarget = "mobile";
    const nlohmann::json job = f.job();
    REQUIRE(job.contains("quality"));
    CHECK(job["quality"]["target"] == "mobile");
    CHECK(job["quality"]["nanite"] == false);
    CHECK(job["quality"]["lod_count"] == 3);
    CHECK(job["quality"]["collision"] == "simple");
    CHECK(job["quality"]["extras"] == nlohmann::json::array());
    f.delivery.project.settings.qualityTarget = "pc_high";
    CHECK(f.job()["quality"]["collision"] == "detailed");
}

TEST_CASE("the Unreal job lists the meshes, kit, materials file and data files of the export", "[core][link][unreal]")
{
    JobFixture f;
    const nlohmann::json job = f.job();
    CHECK(job["format"] == "plynth-unreal-job");
    CHECK(job["version"] == 4);
    CHECK(job["action"] == "send");
    CHECK(job["send"] == nlohmann::json{{"shell", true}, {"openings", true}, {"props", true}});
    CHECK(job["blueprint"] == nlohmann::json{{"name", "BP_My_Flat"},
                                             {"route", "blueprint"},
                                             {"upgrade_old", true},
                                             {"classes", {{"door", nullptr}, {"window", nullptr}, {"light", nullptr}}},
                                             {"type", nullptr}});
    CHECK(job["assembly_file"].is_null());
    CHECK(job["world"] == nlohmann::json{{"spatially_loaded", true}, {"hlod_layer", nullptr}});
    CHECK_FALSE(job.contains("grouped"));
    CHECK(job["library"].is_null());
    CHECK(job["parts"].is_null());
    CHECK(job["job_id"] == "link-3f9a07c1");
    CHECK(job["plynth_version"] == PLYNTH_EXPECTED_VERSION);
    CHECK(job["building"] == "My_Flat");
    CHECK(job["content_path"] == "/Game/Plynth/My_Flat");
    CHECK(pathFromUtf8(job["project_folder"].get<std::string>()) == f.projectFolder);
    CHECK(pathFromUtf8(job["source_folder"].get<std::string>()) == f.out);
    CHECK(pathFromUtf8(job["result_file"].get<std::string>()) == f.resultFile());
    CHECK(job["project_folder"].get<std::string>().find('\\') == std::string::npos);
    CHECK(job["pack_materials"] == true);

    REQUIRE(job["meshes"].size() == 1);
    CHECK(job["meshes"][0] == nlohmann::json{{"group", "building"},
                                             {"file", "My_Flat.fbx"},
                                             {"actor", "My_Flat"},
                                             {"assets", nlohmann::json::array({nlohmann::json{{"asset", "SM_My_Flat"}, {"translucent", false}}})}});
    CHECK(job["instances"].is_null());
    CHECK(job["kit"] == nlohmann::json{{"content_path", "/Game/Plynth/Kit"},
                                       {"file", "My_Flat_Kit.fbx"},
                                       {"pieces", nlohmann::json::array({"SM_Kit_Wall_50x300x20_3f9a07"})}});
    CHECK(job["data_files"] == nlohmann::json{"My_Flat_gameplay.json", "My_Flat_licenses.json", "My_Flat_Kit_layout.json"});
    CHECK(job["level"] == nlohmann::json{{"place_actors", true}, {"tag", "Plynth:My_Flat"}, {"starter_level", true}});
    CHECK(job["checks"].is_null());

    // Core only names the materials file; it makes no texture or material entries of its own.
    CHECK(job["materials_file"] == "My_Flat_materials.json");
    CHECK_FALSE(job.contains("textures"));
    CHECK_FALSE(job.contains("materials"));
}

TEST_CASE("a native job leaves the kit pieces of the bundle to the kit step", "[core][link][unreal]")
{
    JobFixture f;
    f.writeOut("My_Flat_link.json", R"({"building": "My_Flat", "meshes": [
        {"asset": "SM_My_Flat_f1_Slab", "translucent": false},
        {"asset": "SM_Kit_Wall_50x300x20_3f9a07", "translucent": false}]})");
    f.exported.engine = BuildEngine::Native;
    f.exported.linkBundleFile = f.out / "My_Flat_link.json";
    f.exported.fileOutputs.clear();
    f.exported.files.clear();
    f.exported.kit.file.clear();
    f.exported.kit.bundle = true;
    const nlohmann::json job = f.job();
    REQUIRE(job["meshes"].size() == 1);
    CHECK(job["meshes"][0]["assets"] == nlohmann::json::parse(R"([{"asset": "SM_My_Flat_f1_Slab", "translucent": false}])"));
    CHECK(job["kit"]["bundle"] == true);
    CHECK(job["kit"]["pieces"] == nlohmann::json::array({"SM_Kit_Wall_50x300x20_3f9a07"}));
}

TEST_CASE("the Unreal job lists the moving pieces file and carries the starter level switch", "[core][link][unreal]")
{
    JobFixture f;
    writeFile(f.out / "My_Flat_Openings.fbx", "FAKEFBX");
    writeFile(f.out / "My_Flat_openings.json", "{}");
    nlohmann::json job = f.job();
    const nlohmann::json files = job["data_files"];
    CHECK(std::find(files.begin(), files.end(), "My_Flat_openings.json") != files.end());
    // Only the data file is listed; the pieces' FBX file is found through it and is never a building mesh.
    REQUIRE(job["meshes"].size() == 1);
    CHECK(job["meshes"][0]["assets"][0]["asset"] == "SM_My_Flat");
    CHECK(job["level"]["starter_level"] == true);

    f.delivery.options.starterLevel = false;
    job = f.job();
    CHECK(job["level"]["starter_level"] == false);
}

TEST_CASE("an Unreal job without materials, grouped, holds meshes only", "[core][link][unreal]")
{
    JobFixture f;
    f.delivery.options.packMaterials = false;
    f.delivery.grouped = true;
    f.exported.fileOutputs.clear();
    f.exported.fileOutputs.push_back({"structure", "My_Flat_Walls.fbx", 4, 40, "Walls"});
    f.exported.fileOutputs.push_back({"furniture_r3", "My_Flat_Furniture_Kitchen.fbx", 4, 40, "Furniture Kitchen"});
    f.exported.kit = {};
    f.exported.gameplay = {};
    f.exported.licenses = {};
    const nlohmann::json job = f.job();
    CHECK(job["pack_materials"] == false);
    CHECK_FALSE(job.contains("grouped"));
    CHECK(job["materials_file"].is_null());
    CHECK(job["kit"].is_null());
    CHECK(job["data_files"].empty());
    REQUIRE(job["meshes"].size() == 2);
    CHECK(job["meshes"][0] == nlohmann::json{{"group", "structure"},
                                             {"file", "My_Flat_Walls.fbx"},
                                             {"actor", "My_Flat_Walls"},
                                             {"assets", nlohmann::json::array({nlohmann::json{{"asset", "SM_My_Flat_Walls"}, {"translucent", false}}})}});
    CHECK(job["meshes"][1]["group"] == "furniture_r3");
    CHECK(job["meshes"][1]["assets"][0]["asset"] == "SM_My_Flat_Furniture_Kitchen");
}

TEST_CASE("an export without a materials file gives a job without one", "[core][link][unreal]")
{
    JobFixture f;
    f.exported.materialsFile.clear();
    CHECK(f.job()["materials_file"].is_null());

    // A file outside the source folder is never named.
    f.exported.materialsFile = f.tmp.path() / "elsewhere" / "My_Flat_materials.json";
    CHECK(f.job()["materials_file"].is_null());
}

TEST_CASE("a swap probe goes into the checks of the job, and a plain job keeps it null", "[core][link][unreal]")
{
    JobFixture f;
    UnrealJobChecks checks;
    checks.enabled = true;
    checks.swapProbe = "Wall_w3_Left";
    const nlohmann::json probed = f.job(checks);
    REQUIRE(probed["checks"].is_object());
    CHECK(probed["checks"]["swap_probe"] == "Wall_w3_Left");

    checks.swapProbe.clear();
    CHECK(f.job(checks)["checks"]["swap_probe"].is_null());

    // A slot name with a character the schema does not allow is refused by the schema.
    nlohmann::json bad = probed;
    bad["checks"]["swap_probe"] = "Wall w3";
    CHECK_FALSE(schemaProblem("unreal-job.schema.json", bad).empty());
}

TEST_CASE("the version 1 job schema is kept for older fixtures", "[core][link][unreal]")
{
    JobFixture f;
    nlohmann::json old = asVersion3(f.job());
    old["version"] = 1;
    old.erase("reuse");
    old.erase("quality");
    old.erase("send");
    old.erase("library");
    old.erase("parts");
    old.erase("materials_file");
    old.erase("instances");
    old["level"].erase("starter_level");
    for (nlohmann::json& mesh : old["meshes"]) {
        mesh["asset"] = mesh["assets"][0]["asset"];
        mesh.erase("assets");
    }
    old["textures"] = nlohmann::json::array();
    old["materials"] = nlohmann::json::array();
    INFO(schemaProblem("unreal-job.v1.schema.json", old));
    CHECK(schemaProblem("unreal-job.v1.schema.json", old).empty());
    CHECK_FALSE(schemaProblem("unreal-job.schema.json", old).empty());
}

TEST_CASE("a version 2 Unreal job still fits its own schema and not the current one", "[core][link][unreal][contract444]")
{
    JobFixture f;
    nlohmann::json old = asVersion3(f.job());
    old["version"] = 2;
    old.erase("reuse");
    old.erase("send");
    old.erase("library");
    old.erase("parts");
    INFO(schemaProblem("unreal-job.v2.schema.json", old));
    CHECK(schemaProblem("unreal-job.v2.schema.json", old).empty());
    CHECK_FALSE(schemaProblem("unreal-job.schema.json", old).empty());
}

TEST_CASE("the Unreal job schema takes the library and parts entries and the send set", "[core][link][unreal][contract444]")
{
    JobFixture f;
    nlohmann::json job = f.job();
    for (const nlohmann::json& send : {nlohmann::json{{"shell", true}, {"openings", false}, {"props", false}},
                                       nlohmann::json{{"shell", false}, {"openings", true}, {"props", true}}}) {
        job["send"] = send;
        CHECK(schemaProblem("unreal-job.schema.json", job).empty());
    }
    job["send"] = "furniture";
    CHECK_FALSE(schemaProblem("unreal-job.schema.json", job).empty());
    job["send"] = "all";
    CHECK_FALSE(schemaProblem("unreal-job.schema.json", job).empty());
    job["send"] = nlohmann::json{{"shell", true}, {"openings", true}};
    CHECK_FALSE(schemaProblem("unreal-job.schema.json", job).empty());
    job["send"] = nlohmann::json{{"shell", false}, {"openings", true}, {"props", true}};
    job["library"] = nlohmann::json{{"content_path", "/Game/Plynth/Library"}, {"manifest_file", "My_Flat_library.json"}};
    job["parts"] = nlohmann::json{
        {"placements_file", "My_Flat_parts.json"},
        {"meshes", nlohmann::json::array({nlohmann::json{
                       {"group", "building"},
                       {"file", "My_Flat_Parts.fbx"},
                       {"actor", "My_Flat_Parts"},
                       {"assets", nlohmann::json::array({nlohmann::json{{"asset", "SM_My_Flat_Parts_f1"}, {"translucent", false}}})}}})}};
    INFO(schemaProblem("unreal-job.schema.json", job));
    CHECK(schemaProblem("unreal-job.schema.json", job).empty());
    job["library"]["content_path"] = "/Game/Plynth/My_Flat";
    CHECK_FALSE(schemaProblem("unreal-job.schema.json", job).empty());
}

TEST_CASE("an Unreal job for the self check carries the walls' bounds and the picture", "[core][link][unreal]")
{
    JobFixture f;
    UnrealJobChecks checks;
    checks.enabled = true;
    checks.expectedBounds = expectedWallBounds(f.delivery.project);
    checks.screenshot = f.tmp.path() / "shots" / "flat.png";
    REQUIRE(checks.expectedBounds);
    const nlohmann::json job = f.job(checks);
    REQUIRE(job["checks"].is_object());
    CHECK(job["checks"]["expected_bounds"]["min"] ==
          nlohmann::json{checks.expectedBounds->min.x, checks.expectedBounds->min.y, checks.expectedBounds->min.z});
    CHECK(job["checks"]["expected_bounds"]["max"] ==
          nlohmann::json{checks.expectedBounds->max.x, checks.expectedBounds->max.y, checks.expectedBounds->max.z});
    CHECK(pathFromUtf8(job["checks"]["screenshot"].get<std::string>()) == checks.screenshot);

    checks.expectedBounds.reset();
    checks.screenshot.clear();
    const nlohmann::json bare = f.job(checks);
    CHECK(bare["checks"] == nlohmann::json{{"expected_bounds", nullptr}, {"screenshot", nullptr}, {"swap_probe", nullptr}, {"perf", nullptr}});
}

TEST_CASE("an Unreal job of two floors lists every mesh in file order and the instances", "[core][link][unreal][budget]")
{
    JobFixture f;
    f.exported.fileOutputs[0].meshes = {{"SM_My_Flat_f1", 50, 9000, false}, {"SM_My_Flat_f1_Glass", 2, 100, true}, {"SM_My_Flat_f2", 40, 8000, false}};
    f.writeOut("My_Flat_Instances.fbx", "FAKEINSTANCES");
    f.writeOut("My_Flat_instances.json", "{}");
    f.exported.instancesFile = f.out / "My_Flat_Instances.fbx";
    f.exported.instancesData = f.out / "My_Flat_instances.json";
    const nlohmann::json job = f.job();
    REQUIRE(job["meshes"].size() == 1);
    const nlohmann::json& assets = job["meshes"][0]["assets"];
    REQUIRE(assets.size() == 3);
    CHECK(assets[0] == nlohmann::json{{"asset", "SM_My_Flat_f1"}, {"translucent", false}});
    CHECK(assets[1] == nlohmann::json{{"asset", "SM_My_Flat_f1_Glass"}, {"translucent", true}});
    CHECK(assets[2] == nlohmann::json{{"asset", "SM_My_Flat_f2"}, {"translucent", false}});
    CHECK(job["meshes"][0]["actor"] == "My_Flat");
    CHECK(job["instances"] == nlohmann::json{{"file", "My_Flat_Instances.fbx"}, {"placements_file", "My_Flat_instances.json"}});
    CHECK(job["version"] == 4);

    // An instances file outside the source folder is left out.
    f.exported.instancesFile = f.tmp.path() / "Elsewhere" / "My_Flat_Instances.fbx";
    CHECK(f.job()["instances"].is_null());
    CHECK(kUnrealMaxMeshSlots == 64);
}

TEST_CASE("the Unreal job schema wants assets and the instances entry", "[core][link][unreal][budget]")
{
    JobFixture f;
    const nlohmann::json job = f.job();
    nlohmann::json noAssets = job;
    noAssets["meshes"][0].erase("assets");
    CHECK_FALSE(schemaProblem("unreal-job.schema.json", noAssets).empty());
    nlohmann::json emptyAssets = job;
    emptyAssets["meshes"][0]["assets"] = nlohmann::json::array();
    CHECK_FALSE(schemaProblem("unreal-job.schema.json", emptyAssets).empty());
    nlohmann::json noInstances = job;
    noInstances.erase("instances");
    CHECK(schemaProblem("unreal-job.schema.json", noInstances).empty()); // transitional section, optional in version 4
    nlohmann::json badInstances = job;
    badInstances["instances"] = nlohmann::json{{"file", "My_Flat.fbx"}, {"placements_file", "x_instances.json"}};
    CHECK_FALSE(schemaProblem("unreal-job.schema.json", badInstances).empty());
}

TEST_CASE("the Unreal result reads the instances placed and the new check ids", "[core][link][unreal][budget]")
{
    nlohmann::json good = goodResult();
    good["instances"] = 96;
    good["checks"].push_back({{"id", "nanite"}, {"status", "pass"}, {"message", "Nanite is on."}});
    good["checks"].push_back({{"id", "placements"}, {"status", "warning"}, {"message", "One short."}});
    INFO(schemaProblem("unreal-result.schema.json", good));
    REQUIRE(schemaProblem("unreal-result.schema.json", good).empty());
    const UnrealResult read = readUnrealResult(Json::parse(good.dump()), "link-3f9a07c1");
    requireOk(read.status);
    CHECK(read.instances == 96);
    CHECK(read.checks.size() == 3);
    CHECK(readUnrealResult(Json::parse(goodResult().dump()), "link-3f9a07c1").instances == 0);
    CHECK(read.shaderPermutations == 0);

    // Issue 254: the shader permutations of the master the send uses, optional, never below 0.
    nlohmann::json counted = good;
    counted["shader_permutations"] = 4;
    counted["checks"].push_back({{"id", "shader_budget"}, {"status", "pass"}, {"message", "All listed."}});
    REQUIRE(schemaProblem("unreal-result.schema.json", counted).empty());
    CHECK(readUnrealResult(Json::parse(counted.dump()), "link-3f9a07c1").shaderPermutations == 4);
    counted["shader_permutations"] = -2;
    CHECK_FALSE(schemaProblem("unreal-result.schema.json", counted).empty());
    CHECK(readUnrealResult(Json::parse(counted.dump()), "link-3f9a07c1").status.code == ErrorCode::BadFile);
    good["instances"] = -1;
    CHECK_FALSE(schemaProblem("unreal-result.schema.json", good).empty());
    CHECK(readUnrealResult(Json::parse(good.dump()), "link-3f9a07c1").status.code == ErrorCode::BadFile);
}

TEST_CASE("the Unreal result accepts the time of each step", "[core][link][unreal]")
{
    nlohmann::json good = goodResult();
    good["steps"] = nlohmann::json::array({{{"step", "meshes"}, {"ms", 120}}, {{"step", "link_mesh_build"}, {"ms", 80}}});
    INFO(schemaProblem("unreal-result.schema.json", good));
    CHECK(schemaProblem("unreal-result.schema.json", good).empty());
    requireOk(readUnrealResult(Json::parse(good.dump()), "link-3f9a07c1").status);
    good["steps"][0]["ms"] = -1;
    CHECK_FALSE(schemaProblem("unreal-result.schema.json", good).empty());
}

TEST_CASE("the Unreal result is read and checked against its job", "[core][link][unreal]")
{
    const nlohmann::json good = goodResult();
    REQUIRE(schemaProblem("unreal-result.schema.json", good).empty());
    const UnrealResult read = readUnrealResult(Json::parse(good.dump()), "link-3f9a07c1");
    requireOk(read.status);
    CHECK(read.ok);
    CHECK(read.errorCode.empty());
    CHECK(read.engineVersion == "5.8.0");
    CHECK(read.projectName == "MyGame");
    CHECK(read.contentPath == "/Game/Plynth/My_Flat");
    CHECK(read.assets == std::vector<EngineAssetResult>{{"/Game/Plynth/My_Flat/Meshes/SM_My_Flat", "static_mesh", "created"}});
    CHECK(read.actors == std::vector<EngineActorResult>{{"My_Flat", "/Game/Plynth/My_Flat/Meshes/SM_My_Flat", "spawned"}});
    CHECK(read.userSlots == std::vector<EngineSlotResult>{
                                {"/Game/Plynth/My_Flat/Meshes/SM_My_Flat", "Wall_w3_Left", "/Engine/BasicShapes/BasicShapeMaterial", "kept"},
                                {"/Game/Plynth/My_Flat/Meshes/SM_My_Flat", "Wall_w9_Right", "/Game/Mine/M_Brick", "gone"}});
    CHECK(read.checks == std::vector<UnrealCheck>{{"scale", "pass", "Right size."}});
    CHECK(read.screenshot == fs::path("D:/Shots/flat.png"));
    CHECK(read.ms == 5400);

    nlohmann::json failed = good;
    failed["ok"] = false;
    failed["error"] = {{"code", "folder_taken"}, {"message", "Content/Plynth/My_Flat belongs to the Plynth project D:/Other. Rename this project."}};
    failed["assets"] = nlohmann::json::array();
    REQUIRE(schemaProblem("unreal-result.schema.json", failed).empty());
    const UnrealResult refused = readUnrealResult(Json::parse(failed.dump()), "link-3f9a07c1");
    requireOk(refused.status);
    CHECK_FALSE(refused.ok);
    CHECK(refused.errorCode == "folder_taken");
    CHECK(refused.errorMessage.find("belongs to") != std::string::npos);

    // user_slots is optional: a result without it reads as none, one with a bad state is refused.
    nlohmann::json without = good;
    without.erase("user_slots");
    REQUIRE(schemaProblem("unreal-result.schema.json", without).empty());
    const UnrealResult none = readUnrealResult(Json::parse(without.dump()), "link-3f9a07c1");
    requireOk(none.status);
    CHECK(none.userSlots.empty());
    nlohmann::json badSlot = good;
    badSlot["user_slots"][0]["state"] = "lost";
    CHECK(schemaProblem("unreal-result.schema.json", badSlot).empty() == false);
    CHECK(readUnrealResult(Json::parse(badSlot.dump()), "link-3f9a07c1").status.code == ErrorCode::BadFile);
    nlohmann::json newChecks = good;
    newChecks["checks"] = nlohmann::json::array({{{"id", "user_slots"}, {"status", "pass"}, {"message", "Kept."}},
                                                 {{"id", "parents"}, {"status", "pass"}, {"message", "Compiled."}}});
    CHECK(schemaProblem("unreal-result.schema.json", newChecks).empty());

    CHECK(readUnrealResult(Json::parse(good.dump()), "link-00000000").status.code == ErrorCode::BadFile);
    CHECK(readUnrealResult(Json::array(), "link-3f9a07c1").status.code == ErrorCode::BadFile);
    for (const char* key : {"format", "version", "ok", "error", "assets", "actors", "checks", "screenshot", "ms"}) {
        nlohmann::json broken = good;
        broken.erase(key);
        INFO(key);
        CHECK(readUnrealResult(Json::parse(broken.dump()), "link-3f9a07c1").status.code == ErrorCode::BadFile);
    }
    nlohmann::json noReason = good;
    noReason["ok"] = false;
    CHECK(readUnrealResult(Json::parse(noReason.dump()), "link-3f9a07c1").status.code == ErrorCode::BadFile);
    nlohmann::json badStatus = good;
    badStatus["checks"][0]["status"] = "maybe";
    CHECK(readUnrealResult(Json::parse(badStatus.dump()), "link-3f9a07c1").status.code == ErrorCode::BadFile);
}

TEST_CASE("the Unreal scripts folder and editor programs are found", "[core][link][unreal]")
{
    TempDir tmp("unreal-find");
    const fs::path scripts = tmp.path() / "scripts";
    writeFile(scripts / "plynth_link.py", "# stand in\n");
    {
        ScopedEnv variable("PLYNTH_UNREAL_SCRIPTS", pathToUtf8(scripts));
        CHECK(unrealScriptsFolder() == scripts);
    }
    {
        // The repository's own scripts are a valid folder too.
        const fs::path source = fs::path(PLYNTH_SOURCE_DIR) / "engines" / "unreal";
        REQUIRE(fs::is_regular_file(source / "plynth_link.py"));
        ScopedEnv variable("PLYNTH_UNREAL_SCRIPTS", pathToUtf8(source));
        CHECK(unrealScriptsFolder() == source);
    }

    const fs::path root = tmp.path() / "UE_5.8";
    CHECK(unrealInstallAt(root).editorCmd.empty());
    CHECK(unrealInstallAt(root).editor.empty());
    writeFile(root / "Engine" / "Binaries" / "Win64" / "UnrealEditor-Cmd.exe", "MZ");
    writeFile(root / "Engine" / "Binaries" / "Win64" / "UnrealEditor.exe", "MZ");
    const UnrealInstall install = unrealInstallAt(root);
    CHECK(install.root == root);
    CHECK(install.editorCmd == root / "Engine" / "Binaries" / "Win64" / "UnrealEditor-Cmd.exe");
    CHECK(install.editor == root / "Engine" / "Binaries" / "Win64" / "UnrealEditor.exe");
}

TEST_CASE("the Unreal result reads the materials the master could not show exactly", "[core][link][unreal][materialdescription]")
{
    nlohmann::json good = goodResult();
    CHECK(readUnrealResult(Json::parse(good.dump()), "link-3f9a07c1").materialNotExact.empty());
    good["material_not_exact"] = nlohmann::json::array({{{"material", "MI_Velvet"}, {"features", {"sheen", "clear_coat"}}}});
    INFO(schemaProblem("unreal-result.schema.json", good));
    REQUIRE(schemaProblem("unreal-result.schema.json", good).empty());
    const UnrealResult read = readUnrealResult(Json::parse(good.dump()), "link-3f9a07c1");
    requireOk(read.status);
    REQUIRE(read.materialNotExact.size() == 1);
    CHECK(read.materialNotExact[0].material == "MI_Velvet");
    CHECK(read.materialNotExact[0].features == std::vector<std::string>{"sheen", "clear_coat"});
    good["material_not_exact"][0]["features"] = "sheen";
    CHECK(readUnrealResult(Json::parse(good.dump()), "link-3f9a07c1").status.code == ErrorCode::BadFile);
}

TEST_CASE("the contract constants of Unreal 2.0", "[core][link][unreal][contract]")
{
    CHECK(kUnrealJobVersion == 4);
    CHECK(kUnrealResultVersion == 2);
    CHECK(kUnrealKitContentPath == "/Game/Plynth/Kit");
    CHECK(kUnrealClassesContentPath == "/Game/Plynth/Classes");
    CHECK(kUnrealBlueprintPrefix == "BP_");
    CHECK(unrealBlueprintName("My_Flat") == "BP_My_Flat");
    CHECK(unrealRouteName(UnrealRoute::Blueprint) == "blueprint");
    CHECK(unrealRouteName(UnrealRoute::LevelInstance) == "level_instance");
    CHECK(kUnrealRoute == UnrealRoute::Blueprint);
    CHECK(kLinkReportVersion == 2);
}

TEST_CASE("the Unreal job carries the send set, action, classes, world settings and the assembly file", "[core][link][unreal][contract]")
{
    JobFixture f;
    f.delivery.send = EngineSendSet{true, false, true};
    f.delivery.options.doorClass = "/Game/Gameplay/BP_MyDoor";
    f.delivery.options.lightClass = "/Game/Gameplay/BP_MyLight";
    f.delivery.options.spatiallyLoaded = false;
    f.delivery.options.hlodLayer = "/Game/Plynth/HLOD_Plynth_Buildings";
    f.delivery.options.buildingType = "Corner shop";
    f.writeOut("My_Flat_assembly.json", "{}");
    f.exported.assemblyFile = f.out / "My_Flat_assembly.json";
    UnrealJobChecks checks;
    checks.enabled = true;
    checks.perfSeconds = 10;
    const nlohmann::json job = f.job(checks);
    CHECK(job["send"] == nlohmann::json{{"shell", true}, {"openings", false}, {"props", true}});
    CHECK(job["blueprint"]["classes"] == nlohmann::json{{"door", "/Game/Gameplay/BP_MyDoor"}, {"window", nullptr}, {"light", "/Game/Gameplay/BP_MyLight"}});
    CHECK(job["blueprint"]["type"] == "Corner shop");
    CHECK(job["world"] == nlohmann::json{{"spatially_loaded", false}, {"hlod_layer", "/Game/Plynth/HLOD_Plynth_Buildings"}});
    CHECK(job["assembly_file"] == "My_Flat_assembly.json");
    CHECK(job["checks"]["perf"] == nlohmann::json{{"seconds", 10}});

    // An assembly file outside the source folder is left out.
    f.exported.assemblyFile = f.tmp.path() / "Elsewhere" / "My_Flat_assembly.json";
    CHECK(f.job()["assembly_file"].is_null());

    f.delivery.action = EngineAction::Remove;
    CHECK(f.job()["action"] == "remove");
    // A remove job names no meshes and says whether the content folder goes too (issue 242).
    CHECK_FALSE(f.job().contains("meshes"));
    CHECK(f.job()["remove"] == nlohmann::json{{"folder", false}});
    f.delivery.removeFolder = true;
    const nlohmann::json removeJob = f.job();
    CHECK(removeJob["remove"] == nlohmann::json{{"folder", true}});
    INFO(schemaProblem("unreal-job.schema.json", removeJob));
    CHECK(schemaProblem("unreal-job.schema.json", removeJob).empty());
    // A shared clean job (issue 220) names no meshes and says whether it only lists.
    f.delivery.action = EngineAction::CleanShared;
    f.delivery.removeFolder = false;
    CHECK(f.job()["action"] == "clean_shared");
    CHECK_FALSE(f.job().contains("meshes"));
    CHECK_FALSE(f.job().contains("remove"));
    CHECK(f.job()["clean"] == nlohmann::json{{"dry_run", true}});
    f.delivery.cleanDelete = true;
    const nlohmann::json cleanJob = f.job();
    CHECK(cleanJob["clean"] == nlohmann::json{{"dry_run", false}});
    INFO(schemaProblem("unreal-job.schema.json", cleanJob));
    CHECK(schemaProblem("unreal-job.schema.json", cleanJob).empty());
    f.delivery.cleanOnly = {"/Game/Plynth/Shared/Textures/T_free_C_5f6a7b8c"};
    const nlohmann::json onlyJob = f.job();
    CHECK(onlyJob["clean"] == nlohmann::json{{"dry_run", false}, {"only", nlohmann::json::array({"/Game/Plynth/Shared/Textures/T_free_C_5f6a7b8c"})}});
    INFO(schemaProblem("unreal-job.schema.json", onlyJob));
    CHECK(schemaProblem("unreal-job.schema.json", onlyJob).empty());
    f.delivery.cleanDelete = false;
    CHECK(f.job()["clean"] == nlohmann::json{{"dry_run", true}});
    f.delivery.cleanDelete = true;
    f.delivery.action = EngineAction::Send;
    CHECK_FALSE(f.job().contains("remove"));
    CHECK_FALSE(f.job().contains("clean"));

    nlohmann::json bad = job;
    bad["blueprint"]["route"] = "level";
    CHECK_FALSE(schemaProblem("unreal-job.schema.json", bad).empty());
    bad = job;
    bad["blueprint"]["classes"]["door"] = "BP_Door";
    CHECK_FALSE(schemaProblem("unreal-job.schema.json", bad).empty());
    bad = job;
    bad["checks"]["perf"] = nlohmann::json{{"seconds", 0}};
    CHECK_FALSE(schemaProblem("unreal-job.schema.json", bad).empty());
    bad = job;
    bad["action"] = "update";
    CHECK_FALSE(schemaProblem("unreal-job.schema.json", bad).empty());
    bad = job;
    bad["grouped"] = false;
    CHECK_FALSE(schemaProblem("unreal-job.schema.json", bad).empty());
}

TEST_CASE("the job lists the outside only mesh file as a mesh entry of the group exterior", "[core][link][unreal][exterior]")
{
    JobFixture f;
    CHECK(f.job()["meshes"].size() == 1);

    f.writeOut("My_Flat_Exterior.fbx", "FAKEEXTERIOR");
    f.writeOut("My_Flat_exterior.json",
               R"({"format": "plynth-export-exterior", "version": 1, "file": "My_Flat_Exterior.fbx", "back_planes": 2,
                   "meshes": [{"name": "SM_My_Flat_Exterior", "translucent": false}, {"name": "SM_My_Flat_Exterior_Glass", "translucent": true}]})");
    f.exported.exteriorFile = f.out / "My_Flat_Exterior.fbx";
    f.exported.exteriorData = f.out / "My_Flat_exterior.json";
    const nlohmann::json job = f.job();
    REQUIRE(job["meshes"].size() == 2);
    CHECK(job["meshes"][0]["file"] == "My_Flat.fbx");
    const nlohmann::json& entry = job["meshes"][1];
    CHECK(entry["group"] == "exterior");
    CHECK(entry["file"] == "My_Flat_Exterior.fbx");
    CHECK(entry["actor"] == "My_Flat_Exterior");
    REQUIRE(entry["assets"].size() == 2);
    CHECK(entry["assets"][0] == nlohmann::json{{"asset", "SM_My_Flat_Exterior"}, {"translucent", false}});
    CHECK(entry["assets"][1] == nlohmann::json{{"asset", "SM_My_Flat_Exterior_Glass"}, {"translucent", true}});

    // A data file that cannot be read leaves the entry out instead of failing the send.
    f.writeOut("My_Flat_exterior.json", "not json");
    CHECK(f.job()["meshes"].size() == 1);
}

TEST_CASE("a version 3 Unreal job still fits its own schema and not the current one", "[core][link][unreal][contract]")
{
    JobFixture f;
    const nlohmann::json old = asVersion3(f.job());
    INFO(schemaProblem("unreal-job.v3.schema.json", old));
    CHECK(schemaProblem("unreal-job.v3.schema.json", old).empty());
    CHECK_FALSE(schemaProblem("unreal-job.schema.json", old).empty());
    CHECK_FALSE(schemaProblem("unreal-job.v3.schema.json", f.job()).empty());
}

TEST_CASE("the Unreal result reads the interior Blueprint and its data layer, and a result without one reads as none", "[core][link][unreal][contract]")
{
    nlohmann::json v2 = goodResult();
    v2["version"] = 2;
    v2["interior"] = {{"blueprint", "/Game/Plynth/My_Flat/BP_My_Flat_Interior"}, {"data_layer", "/Game/Plynth/DataLayers/DL_Plynth_Interiors"}};
    INFO(schemaProblem("unreal-result.schema.json", v2));
    REQUIRE(schemaProblem("unreal-result.schema.json", v2).empty());
    const UnrealResult read = readUnrealResult(Json::parse(v2.dump()), "link-3f9a07c1");
    requireOk(read.status);
    REQUIRE(read.interior);
    CHECK(read.interior->blueprint == "/Game/Plynth/My_Flat/BP_My_Flat_Interior");
    CHECK(read.interior->dataLayer == std::string(kUnrealInteriorDataLayerPath));

    nlohmann::json flat = v2;
    flat["interior"]["data_layer"] = nullptr;
    REQUIRE(schemaProblem("unreal-result.schema.json", flat).empty());
    const UnrealResult noLayer = readUnrealResult(Json::parse(flat.dump()), "link-3f9a07c1");
    requireOk(noLayer.status);
    REQUIRE(noLayer.interior);
    CHECK(noLayer.interior->dataLayer.empty());

    const UnrealResult none = readUnrealResult(Json::parse(goodResult().dump()), "link-3f9a07c1");
    requireOk(none.status);
    CHECK_FALSE(none.interior);

    nlohmann::json bad = v2;
    bad["interior"] = {{"blueprint", 4}, {"data_layer", nullptr}};
    CHECK_FALSE(schemaProblem("unreal-result.schema.json", bad).empty());
    CHECK(readUnrealResult(Json::parse(bad.dump()), "link-3f9a07c1").status.code == ErrorCode::BadFile);
    nlohmann::json missing = v2;
    missing["interior"].erase("data_layer");
    CHECK_FALSE(schemaProblem("unreal-result.schema.json", missing).empty());
    CHECK(readUnrealResult(Json::parse(missing.dump()), "link-3f9a07c1").status.code == ErrorCode::BadFile);
}

TEST_CASE("the Unreal result of version 2 reads the Blueprint, component counts and perf, and version 1 still reads", "[core][link][unreal][contract]")
{
    nlohmann::json v2 = goodResult();
    v2["version"] = 2;
    v2["blueprint"] = "/Game/Plynth/My_Flat/BP_My_Flat";
    v2["components_added"] = 4;
    v2["components_changed"] = 1;
    v2["components_removed"] = 2;
    v2["old_actors_elsewhere"] = nlohmann::json::array({"L_Town"});
    v2["used_elsewhere"] = nlohmann::json::array({"/Game/Maps/L_Town"});
    v2["removed"] = true;
    v2["perf"] = {{"frame_ms", 6.25}, {"memory_mb", 840.5}};
    v2["assets"].push_back({{"path", "/Game/Plynth/My_Flat/BP_My_Flat"}, {"kind", "blueprint"}, {"action", "created"}});
    v2["checks"].push_back({{"id", "blueprint"}, {"status", "pass"}, {"message", "One Blueprint."}});
    INFO(schemaProblem("unreal-result.schema.json", v2));
    REQUIRE(schemaProblem("unreal-result.schema.json", v2).empty());
    const UnrealResult read = readUnrealResult(Json::parse(v2.dump()), "link-3f9a07c1");
    requireOk(read.status);
    CHECK(read.blueprint == "/Game/Plynth/My_Flat/BP_My_Flat");
    CHECK(read.componentsAdded == 4);
    CHECK(read.componentsChanged == 1);
    CHECK(read.componentsRemoved == 2);
    CHECK(read.oldActorsElsewhere == std::vector<std::string>{"L_Town"});
    CHECK(read.usedElsewhere == std::vector<std::string>{"/Game/Maps/L_Town"});
    CHECK(read.removed);
    REQUIRE(read.perf);
    CHECK(read.perf->frameMs == 6.25);
    CHECK(read.perf->memoryMb == 840.5);

    const UnrealResult v1 = readUnrealResult(Json::parse(goodResult().dump()), "link-3f9a07c1");
    requireOk(v1.status);
    CHECK(v1.blueprint.empty());
    CHECK(v1.componentsAdded == 0);
    CHECK(v1.oldActorsElsewhere.empty());
    CHECK(v1.usedElsewhere.empty());
    CHECK_FALSE(v1.removed);
    CHECK_FALSE(v1.perf);
    CHECK(schemaProblem("unreal-result.v1.schema.json", goodResult()).empty());

    nlohmann::json badPerf = v2;
    badPerf["perf"] = {{"frame_ms", "fast"}, {"memory_mb", 1}};
    CHECK_FALSE(schemaProblem("unreal-result.schema.json", badPerf).empty());
    CHECK(readUnrealResult(Json::parse(badPerf.dump()), "link-3f9a07c1").status.code == ErrorCode::BadFile);
    nlohmann::json badCount = v2;
    badCount["components_added"] = -1;
    CHECK(readUnrealResult(Json::parse(badCount.dump()), "link-3f9a07c1").status.code == ErrorCode::BadFile);
    nlohmann::json badVersion = v2;
    badVersion["version"] = 3;
    CHECK(readUnrealResult(Json::parse(badVersion.dump()), "link-3f9a07c1").status.code == ErrorCode::BadFile);
}

TEST_CASE("the Unreal job carries the looks when one of them is set, and far glass by default", "[core][link][unreal][looks]")
{
    JobFixture f;
    const nlohmann::json standard = f.job();
    REQUIRE(standard.contains("looks"));
    CHECK(standard["looks"]["far_glass"]["distance"] == kDefaultFarGlassDistance);
    CHECK(standard["looks"]["variation"].is_null());
    CHECK(standard["looks"]["fake_interiors"] == false);
    CHECK(schemaProblem("unreal-job.schema.json", standard).empty());

    JobFixture off;
    off.delivery.options.farGlassDistance = 0.0;
    CHECK_FALSE(off.job().contains("looks"));
    CHECK(unrealLooksJson(off.delivery.options, off.delivery.shared).is_null());

    f.delivery.options.variation.tint = {0.9, 0.85, 0.8};
    f.delivery.options.variation.random = 0.5;
    f.delivery.options.copyVariations["My_Flat2"] = EngineVariation{{1.0, 1.0, 1.0}, 0.6, 0.0, 0.0};
    f.delivery.options.farGlassDistance = 45.0;
    f.delivery.options.fakeInteriors = true;
    f.delivery.shared.bakeWear = true;
    const nlohmann::json job = f.job();
    REQUIRE(job.contains("looks"));
    const nlohmann::json& looks = job["looks"];
    CHECK(looks["variation"]["tint"] == nlohmann::json::array({0.9, 0.85, 0.8}));
    CHECK(looks["variation"]["random"] == 0.5);
    REQUIRE(looks["copies"].size() == 1);
    CHECK(looks["copies"][0]["label"] == "My_Flat2");
    CHECK(looks["copies"][0]["wear"] == 0.6);
    CHECK(looks["shape_wear"] == true);
    CHECK(looks["far_glass"]["distance"] == 45.0);
    CHECK(looks["fake_interiors"] == true);

    // The wear bake alone still sends looks, so the master reads the shape layer; the variation stays null.
    JobFixture shape;
    shape.delivery.shared.bakeWear = true;
    const nlohmann::json shaped = shape.job();
    CHECK(shaped["looks"]["variation"].is_null());
    CHECK(shaped["looks"]["far_glass"]["distance"] == kDefaultFarGlassDistance);
    CHECK(shaped["looks"]["shape_wear"] == true);

    nlohmann::json bad = job;
    bad["looks"]["variation"]["wear"] = 2;
    CHECK_FALSE(schemaProblem("unreal-job.schema.json", bad).empty());
    bad = job;
    bad["looks"]["far_glass"]["distance"] = 0;
    CHECK_FALSE(schemaProblem("unreal-job.schema.json", bad).empty());
}

TEST_CASE("the Unreal job carries packed_level only when the link asks for it", "[core][link][unreal][packed]")
{
    JobFixture f;
    CHECK_FALSE(f.job().contains("packed_level"));
    f.delivery.options.packedLevel = true;
    const nlohmann::json job = f.job();
    CHECK(job["packed_level"] == true);
    CHECK(schemaProblem("unreal-job.schema.json", job).empty());
}

TEST_CASE("the Unreal job carries light_scale only when the link sets one", "[core][link][unreal][lights]")
{
    JobFixture f;
    CHECK_FALSE(f.job().contains("light_scale"));
    f.delivery.options.lightScale = 0.005;
    const nlohmann::json job = f.job();
    CHECK(job["light_scale"] == 0.005);
    CHECK(schemaProblem("unreal-job.schema.json", job).empty());
}

TEST_CASE("the Unreal result reads the packed level and a result without one reads as none", "[core][link][unreal][packed]")
{
    nlohmann::json v2 = goodResult();
    v2["version"] = 2;
    v2["packed"] = {{"blueprint", "/Game/Plynth/My_Flat/BPP_My_Flat"}, {"level", "/Game/Plynth/My_Flat/LV_My_Flat_Packed"}};
    INFO(schemaProblem("unreal-result.schema.json", v2));
    REQUIRE(schemaProblem("unreal-result.schema.json", v2).empty());
    const UnrealResult read = readUnrealResult(Json::parse(v2.dump()), "link-3f9a07c1");
    requireOk(read.status);
    REQUIRE(read.packed);
    CHECK(read.packed->blueprint == "/Game/Plynth/My_Flat/BPP_My_Flat");
    CHECK(read.packed->level == "/Game/Plynth/My_Flat/LV_My_Flat_Packed");

    CHECK_FALSE(readUnrealResult(Json::parse(goodResult().dump()), "link-3f9a07c1").packed);

    nlohmann::json bad = v2;
    bad["packed"] = {{"blueprint", 4}, {"level", "x"}};
    CHECK_FALSE(schemaProblem("unreal-result.schema.json", bad).empty());
    CHECK(readUnrealResult(Json::parse(bad.dump()), "link-3f9a07c1").status.code == ErrorCode::BadFile);
    nlohmann::json missing = v2;
    missing["packed"].erase("level");
    CHECK_FALSE(schemaProblem("unreal-result.schema.json", missing).empty());
    CHECK(readUnrealResult(Json::parse(missing.dump()), "link-3f9a07c1").status.code == ErrorCode::BadFile);
}

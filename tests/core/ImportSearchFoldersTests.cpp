#include "CatalogSupport.h"
#include "FakeBlender.h"
#include "SchemaSupport.h"

#include <plynth/core/Blender.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/catalog/AssetImport.h>
#include <plynth/core/catalog/AssetJobs.h>
#include <plynth/core/catalog/Importer.h>
#include <plynth/core/catalog/MaterialImporter.h>
#include <plynth/core/catalog/MaterialJobs.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <string>

using namespace plynth;
namespace fs = std::filesystem;
using Json = nlohmann::json;

namespace {

// A source that is a file or folder on disk.
ImportSource diskSource(const fs::path& file)
{
    ImportSource s;
    s.file = file;
    return s;
}

// The params of the last job the fake Blender beside exe got.
Json lastJobParams(const fs::path& exe)
{
    std::ifstream in(exe.parent_path() / "fake_jobs.log");
    std::string line, last;
    while (std::getline(in, line)) {
        if (!line.empty()) last = line;
    }
    return Json::parse(last)["params"];
}

}

TEST_CASE("a model one folder down gets the picked folder as a search folder", "[core][assetimport]") {
    plynth::test::TempDir tmp("search-plan");
    plynth::test::writeBytes(tmp.path() / "Chair" / "source" / "chair.fbx", "x");
    plynth::test::writeBytes(tmp.path() / "Chair" / "textures" / "chair_BaseColor.png", "x");
    plynth::test::writeBytes(tmp.path() / "Table" / "table.fbx", "x");
    const Importer* local = findImporter("local_file");
    ImportPlan plan;

    plynth::test::requireOk(local->plan(diskSource(tmp.path() / "Chair"), tmp.path(), plan));
    REQUIRE(plan.file == tmp.path() / "Chair" / "source" / "chair.fbx");
    REQUIRE(plan.searchFolders.size() == 1);
    CHECK(fs::equivalent(plan.searchFolders[0], tmp.path() / "Chair"));
    CHECK(plan.searchFolders[0].is_absolute());

    plynth::test::requireOk(local->plan(diskSource(tmp.path() / "Table"), tmp.path(), plan));
    CHECK(plan.searchFolders.empty());

    plynth::test::requireOk(local->plan(diskSource(tmp.path() / "Chair" / "source" / "chair.fbx"), tmp.path(), plan));
    CHECK(plan.searchFolders.empty());
}

TEST_CASE("search_folders is written only when there are folders", "[core][assetimport]") {
    plynth::test::TempDir tmp("search-job");
    const fs::path result = tmp.path() / "result.json";
    CleanupJob cleanup;
    cleanup.sourceFile = tmp.path() / "Chair" / "source" / "chair.fbx";
    cleanup.format = std::string(kFormatFbx);
    cleanup.assetId = "chair";
    cleanup.outputFolder = tmp.path() / "out";

    const Json plain = makeCleanupJob(cleanup, "chair-1a2b3c4d", result);
    CHECK_FALSE(plain["params"].contains("search_folders"));
    CHECK(plynth::test::schemaProblem("blender-job.schema.json", plain).empty());

    cleanup.searchFolders = {tmp.path() / "Chair"};
    const Json found = makeCleanupJob(cleanup, "chair-1a2b3c4d", result);
    REQUIRE(found["params"]["search_folders"].size() == 1);
    CHECK(found["params"]["search_folders"][0] == pathToUtf8(tmp.path() / "Chair"));
    CHECK(plynth::test::schemaProblem("blender-job.schema.json", found).empty());

    MaterialCleanupJob material;
    material.workerSource = std::string(kMaterialSourceTextureSet);
    material.path = tmp.path() / "Wood";
    material.outputFolder = tmp.path() / "out";
    const Json noFolders = makeMaterialCleanupJob(material, "wood-1a2b3c4d", result);
    CHECK_FALSE(noFolders["params"].contains("search_folders"));
    CHECK(plynth::test::schemaProblem("blender-job.schema.json", noFolders).empty());

    material.searchFolders = {tmp.path() / "Wood", tmp.path() / "Shared"};
    const Json withFolders = makeMaterialCleanupJob(material, "wood-1a2b3c4d", result);
    REQUIRE(withFolders["params"]["search_folders"].size() == 2);
    CHECK(withFolders["params"]["search_folders"][1] == pathToUtf8(tmp.path() / "Shared"));
    CHECK(plynth::test::schemaProblem("blender-job.schema.json", withFolders).empty());
}

TEST_CASE("importing a folder with the model one level down sends the folder to Blender", "[core][assetimport]") {
    plynth::test::TestLibrary lib("search-import");
    const fs::path exe = plynth::test::makeFakeBlender(lib.tmp.path() / "blender", "5.2.0");
    ImportContext context;
    context.library = lib.paths;
    context.blender = inspectBlender(exe);
    context.run.scriptsFolder = plynth::test::makeFakeScripts(lib.tmp.path() / "scripts");
    const fs::path chair = lib.tmp.path() / "in" / "Chair";
    plynth::test::writeBytes(chair / "source" / "chair.fbx", "x");
    plynth::test::writeBytes(chair / "textures" / "chair_BaseColor.png", "x");

    ImportRequest request;
    request.source.file = chair;
    plynth::test::requireOk(importAsset(*lib.catalog, context, request).status);
    const Json params = lastJobParams(exe);
    REQUIRE(params["search_folders"].size() == 1);
    CHECK(fs::equivalent(pathFromUtf8(params["search_folders"][0].get<std::string>()), chair));

    plynth::test::writeBytes(lib.tmp.path() / "in" / "Lamp" / "lamp.fbx", "x");
    request.source.file = lib.tmp.path() / "in" / "Lamp";
    plynth::test::requireOk(importAsset(*lib.catalog, context, request).status);
    CHECK_FALSE(lastJobParams(exe).contains("search_folders"));
}

#include "CatalogSupport.h"
#include "FakeBlender.h"
#include "SchemaSupport.h"

#include <plynth/core/Blender.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/catalog/AssetImport.h>
#include <plynth/core/catalog/AssetJobs.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <string>

using namespace plynth;
namespace fs = std::filesystem;

namespace {

// A library, a fake Blender and an import context.
struct NormalFixture {
    explicit NormalFixture(const std::string& tag) : lib(tag)
    {
        exe = plynth::test::makeFakeBlender(lib.tmp.path() / "blender", "5.2.0", "");
        context.library = lib.paths;
        context.blender = inspectBlender(exe);
        context.run.scriptsFolder = plynth::test::makeFakeScripts(lib.tmp.path() / "scripts");
    }

    // A request for a file in the temporary folder.
    ImportRequest request(const std::string& name) const
    {
        const fs::path file = lib.tmp.path() / "in" / pathFromUtf8(name);
        plynth::test::writeBytes(file, "o");
        ImportRequest r;
        r.source.file = file;
        return r;
    }

    // The params of the last cleanup job the fake Blender got.
    Json lastCleanup() const
    {
        std::ifstream in(exe.parent_path() / "fake_jobs.log");
        Json found;
        for (std::string line; std::getline(in, line);) {
            if (line.empty()) continue;
            const Json job = Json::parse(line);
            if (job["task"] == "cleanup_asset") found = job["params"];
        }
        return found;
    }

    plynth::test::TestLibrary lib;
    fs::path exe;
    ImportContext context;
};

// Checks a job against the published job schema.
std::string jobProblem(const Json& job)
{
    return plynth::test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
}

}

TEST_CASE("the cleanup job names the normal convention only when it is not auto", "[core][import][normal][schema]") {
    plynth::test::TempDir tmp("normal-job");
    CleanupJob cleanup;
    cleanup.sourceFile = tmp.path() / "crate.fbx";
    cleanup.format = "fbx";
    cleanup.assetId = "crate";
    cleanup.outputFolder = tmp.path() / "item";
    const fs::path result = tmp.path() / "result.json";

    const Json plain = makeCleanupJob(cleanup, "crate-1a2b3c4d", result);
    CHECK_FALSE(plain["params"].contains("normal"));
    CHECK(jobProblem(plain).empty());

    cleanup.normal = NormalConvention::DirectX;
    const Json flipped = makeCleanupJob(cleanup, "crate-1a2b3c4d", result);
    CHECK(flipped["params"]["normal"] == "directx");
    CHECK(jobProblem(flipped).empty());

    cleanup.normal = NormalConvention::OpenGl;
    Json kept = makeCleanupJob(cleanup, "crate-1a2b3c4d", result);
    CHECK(kept["params"]["normal"] == "opengl");
    CHECK(jobProblem(kept).empty());

    kept["params"]["normal"] = "sideways";
    CHECK_FALSE(jobProblem(kept).empty());
}

TEST_CASE("an import hands its normal convention to the cleanup", "[core][import][normal]") {
    NormalFixture f("normal-import");
    plynth::test::requireOk(importAsset(*f.lib.catalog, f.context, f.request("plain.fbx")).status);
    CHECK_FALSE(f.lastCleanup().contains("normal"));

    ImportRequest request = f.request("crate.fbx");
    request.normal = NormalConvention::DirectX;
    plynth::test::requireOk(importAsset(*f.lib.catalog, f.context, request).status);
    CHECK(f.lastCleanup()["normal"] == "directx");

    ImportRequest kept = f.request("box.fbx");
    kept.normal = NormalConvention::OpenGl;
    plynth::test::requireOk(importAsset(*f.lib.catalog, f.context, kept).status);
    CHECK(f.lastCleanup()["normal"] == "opengl");
}

TEST_CASE("cleaning an asset again never flips its normal maps a second time", "[core][import][normal]") {
    NormalFixture f("normal-again");
    ImportRequest request = f.request("crate.fbx");
    request.normal = NormalConvention::DirectX;
    plynth::test::requireOk(importAsset(*f.lib.catalog, f.context, request).status);

    plynth::test::requireOk(reorientAsset(*f.lib.catalog, f.context, "crate", 90, 0, 0).status);
    const Json again = f.lastCleanup();
    CHECK(again["source"]["format"] == "blend");
    CHECK(again["normal"] == "opengl");
}

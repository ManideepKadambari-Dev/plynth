#include "NativeTestScene.h"
#include "../SchemaSupport.h"

#include <plynth/core/native/LinkBundle.h>
#include <plynth/core/native/NativeParts.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <fstream>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

TEST_CASE("a native send writes the parts file of its library assets from the scene", "[core][native][parts]") {
    TempDir dir("nparts-file");
    NativeScene scene = sampleScene(dir.path());
    scene.instances[2].kind = "item";
    scene.instances[2].transform[12] = 3.0;
    scene.instances[2].transform[13] = 4.0;
    scene.instances[2].transform[14] = 0.5;
    const fs::path out = dir.path() / "out";
    fs::create_directories(out);
    const LinkBundleMade made = makeLinkBundle(scene, out, nullptr, {}, LinkBundleSettings{});
    requireOk(made.status);

    const NativePartsOutcome written = writeNativeParts(scene, made.bundle, out, "Sample");
    requireOk(written.status);
    CHECK(written.fileName == "Sample_parts.json");
    CHECK(written.placements == 1);
    std::ifstream in(out / written.fileName, std::ios::binary);
    const nlohmann::json json = nlohmann::json::parse(in);
    INFO(schemaProblem("export-instances.schema.json", json));
    CHECK(schemaProblem("export-instances.schema.json", json).empty());
    REQUIRE(json.at("meshes").size() == 1);
    const nlohmann::json& mesh = json.at("meshes")[0];
    CHECK(mesh.at("kind") == "item");
    CHECK(mesh.at("library").at("asset") == "chair_oak");
    CHECK(mesh.at("library").at("variant") == "ab12cd");
    CHECK(mesh.at("mesh") == made.bundle.meshes[scene.instances[2].mesh].asset);
    REQUIRE(mesh.at("placements").size() == 1);
    const nlohmann::json& matrix = mesh.at("placements")[0].at("matrix");
    // Row by row: the move is the last number of each of the first three rows.
    CHECK(matrix[3] == 3.0);
    CHECK(matrix[7] == 4.0);
    CHECK(matrix[11] == 0.5);
}

TEST_CASE("a part kind is written as part and a scene with no library asset writes no parts file", "[core][native][parts]") {
    TempDir dir("nparts-kind");
    NativeScene scene = sampleScene(dir.path());
    scene.instances[2].kind = "column";
    const fs::path out = dir.path() / "out";
    fs::create_directories(out);
    const LinkBundleMade made = makeLinkBundle(scene, out, nullptr, {}, LinkBundleSettings{});
    requireOk(made.status);
    const NativePartsOutcome part = writeNativeParts(scene, made.bundle, out, "Sample");
    requireOk(part.status);
    std::ifstream in(out / part.fileName, std::ios::binary);
    CHECK(nlohmann::json::parse(in).at("meshes")[0].at("kind") == "part");

    scene.instances[2].library.reset();
    const NativePartsOutcome none = writeNativeParts(scene, made.bundle, out, "Other");
    requireOk(none.status);
    CHECK(none.fileName.empty());
    CHECK_FALSE(fs::exists(out / "Other_parts.json"));
}

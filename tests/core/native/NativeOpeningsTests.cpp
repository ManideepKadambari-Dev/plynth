#include "NativeTestScene.h"

#include <plynth/core/native/LinkBundle.h>
#include <plynth/core/native/NativeOpenings.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <fstream>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

TEST_CASE("a native send writes the moving pieces as an openings file of the bundle's meshes", "[core][native][openings]") {
    TempDir dir("nopen-file");
    NativeScene scene = sampleScene(dir.path());
    const fs::path out = dir.path() / "out";
    fs::create_directories(out);
    const LinkBundleMade made = makeLinkBundle(scene, out, nullptr, {}, LinkBundleSettings{});
    requireOk(made.status);

    const NativeOpeningsOutcome written = writeNativeOpenings(scene, made.bundle, out, "Sample");
    requireOk(written.status);
    CHECK(written.fileName == "Sample_openings.json");
    CHECK(written.pieces == 1);
    std::ifstream in(out / written.fileName, std::ios::binary);
    const nlohmann::json json = nlohmann::json::parse(in);
    CHECK(json.at("format") == "plynth-openings");
    CHECK(json.at("version") == 3);
    CHECK(json.at("bundle") == true);
    CHECK(json.at("file") == "Sample_Openings.fbx");
    REQUIRE(json.at("pieces").size() == 1);
    const nlohmann::json& piece = json.at("pieces")[0];
    CHECK(piece.at("mesh") == made.bundle.meshes[scene.instances[2].mesh].asset);
    CHECK(piece.at("opening") == "o1");
    CHECK(piece.at("kind") == "door");
    CHECK(piece.at("part") == "leaf");
    CHECK(piece.at("hinge") == nlohmann::json::array({1.0, 2.0, 0.0}));
    CHECK(piece.at("axis") == nlohmann::json::array({0.0, 0.0, 1.0}));
    CHECK(piece.at("open_angle") == 80.0);
    CHECK(piece.at("hash") == scene.meshes[scene.instances[2].mesh].hash);
}

TEST_CASE("a scene with no moving piece writes no openings file", "[core][native][openings]") {
    TempDir dir("nopen-none");
    NativeScene scene = sampleScene(dir.path());
    for (NativeInstance& instance : scene.instances) instance.opening.reset();
    const fs::path out = dir.path() / "out";
    fs::create_directories(out);
    const LinkBundleMade made = makeLinkBundle(scene, out, nullptr, {}, LinkBundleSettings{});
    requireOk(made.status);
    const NativeOpeningsOutcome written = writeNativeOpenings(scene, made.bundle, out, "Sample");
    requireOk(written.status);
    CHECK(written.fileName.empty());
    CHECK_FALSE(fs::exists(out / "Sample_openings.json"));
}

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>

#include "NativeTestScenes.h"

#include <plynth/core/native/NativeChecks.h>

using namespace plynth;
using namespace plynth::testscenes;

namespace {

const QualityCheckResult* find(const std::vector<QualityCheckResult>& results, const std::string& id) {
    for (const auto& r : results)
        if (r.id == id)
            return &r;
    return nullptr;
}

// A scene that follows every rule.
NativeScene cleanScene() {
    NativeScene scene = twoFloorScene();
    for (auto& mesh : scene.meshes)
        mesh.collision = AssemblyCollision::Box;
    // Each of the prop's six faces has its own place in the UV square, as furniture should.
    auto& uvs = scene.meshes[1].uvs[0];
    for (std::size_t i = 0; i < uvs.size(); ++i)
        uvs[i] = {(uvs[i].x * 0.9f + static_cast<float>(i / 4 % 3)) / 3.0f, (uvs[i].y * 0.9f + static_cast<float>(i / 12)) / 2.0f};
    return scene;
}

}

TEST_CASE("a clean scene passes every native check", "[native][checks]") {
    const auto results = runNativeQualityChecks(cleanScene());
    REQUIRE(results.size() == 10);
    for (const auto& r : results) {
        INFO(r.id << ": " << r.message);
        CHECK(r.status == QualityStatus::Pass);
        CHECK(r.phase == QualityPhase::Scene);
    }
}

TEST_CASE("an empty mesh fails the triangle check", "[native][checks]") {
    NativeScene scene = cleanScene();
    scene.meshes[1].indices.clear();
    scene.meshes[1].submeshes.clear();
    const auto results = runNativeQualityChecks(scene);
    CHECK(find(results, "triangles")->status == QualityStatus::Fail);
    CHECK_FALSE(find(results, "triangles")->findings.empty());
}

TEST_CASE("many triangles warn", "[native][checks]") {
    NativeCheckParams params;
    params.objectTriangles = 10;
    const auto results = runNativeQualityChecks(cleanScene(), params);
    CHECK(find(results, "triangles")->status == QualityStatus::Warning);
}

TEST_CASE("the naming rules follow the profile", "[native][checks]") {
    NativeScene scene = cleanScene();
    NativeCheckParams plain;
    plain.profile = ExportProfile::Plain;
    CHECK(find(runNativeQualityChecks(scene, plain), "naming")->status == QualityStatus::Fail);
    CHECK(find(runNativeQualityChecks(scene), "naming")->status == QualityStatus::Pass);
    scene.meshes[0].name = "Wall One";
    CHECK(find(runNativeQualityChecks(scene), "naming")->status == QualityStatus::Fail);
}

TEST_CASE("a mesh with no UVs fails and a missing lightmap set fails when asked", "[native][checks]") {
    NativeScene scene = cleanScene();
    CHECK(find(runNativeQualityChecks(scene), "uvs")->status == QualityStatus::Pass);
    NativeCheckParams baked;
    baked.lightmapUvs = true;
    CHECK(find(runNativeQualityChecks(scene, baked), "uvs")->status == QualityStatus::Fail);
    scene.meshes[0].uvs.clear();
    CHECK(find(runNativeQualityChecks(scene), "uvs")->status == QualityStatus::Fail);
}

TEST_CASE("collision is missing for walls", "[native][checks]") {
    NativeScene scene = cleanScene();
    scene.meshes[0].collision = AssemblyCollision::None;
    CHECK(find(runNativeQualityChecks(scene), "collision")->status == QualityStatus::Fail);
    NativeCheckParams plain;
    plain.profile = ExportProfile::Plain;
    CHECK(find(runNativeQualityChecks(scene, plain), "collision") == nullptr);
}

TEST_CASE("the walls' bounds are compared with the plan", "[native][checks]") {
    NativeCheckParams params;
    params.wallsMin = std::array<double, 3>{0, 0, 0};
    params.wallsMax = std::array<double, 3>{12, 0.3, 3};
    CHECK(find(runNativeQualityChecks(cleanScene(), params), "scale")->status == QualityStatus::Pass);
    params.wallsMax = std::array<double, 3>{13, 0.3, 3};
    CHECK(find(runNativeQualityChecks(cleanScene(), params), "scale")->status == QualityStatus::Fail);
}

TEST_CASE("walls that end inside their rounded corners match the plan and a wrong scale still fails", "[native][checks]") {
    const auto scaleOf = [](const NativeCheckParams& params) { return find(runNativeQualityChecks(cleanScene(), params), "scale")->status; };
    NativeCheckParams params;
    params.wallsMin = std::array<double, 3>{0, 0, 0};
    params.wallsMax = std::array<double, 3>{12.004, 0.3, 3};
    CHECK(scaleOf(params) == QualityStatus::Fail);
    params.wallsMinRounded = std::array<double, 3>{0, 0, 0};
    params.wallsMaxRounded = std::array<double, 3>{11.997, 0.3, 3};
    CHECK(scaleOf(params) == QualityStatus::Pass);
    // Too large for the plan, then too small even for its rounded corners.
    params.wallsMax = std::array<double, 3>{11.998, 0.3, 3};
    params.wallsMaxRounded = std::array<double, 3>{11.991, 0.3, 3};
    CHECK(scaleOf(params) == QualityStatus::Fail);
    params.wallsMax = std::array<double, 3>{12.02, 0.3, 3};
    params.wallsMaxRounded = std::array<double, 3>{12.013, 0.3, 3};
    CHECK(scaleOf(params) == QualityStatus::Fail);
}

TEST_CASE("a texture much blurrier than the rest is flagged", "[native][checks]") {
    NativeScene scene = cleanScene();
    NativeMaterial sharp;
    sharp.key = "sharp";
    sharp.slot = "sharp_slot";
    NativeMaterial blurry;
    blurry.key = "blurry";
    blurry.slot = "blurry_slot";
    LibraryTexture big;
    big.role = "base_color";
    big.width = 4096;
    big.height = 4096;
    big.file = "x.png";
    LibraryTexture small = big;
    small.width = 64;
    small.height = 64;
    sharp.textures = {big};
    blurry.textures = {small};
    scene.materials = {sharp, blurry};
    scene.meshes[0].submeshes[0].slot = "sharp_slot";
    scene.meshes[1].submeshes[0].slot = "blurry_slot";
    const auto results = runNativeQualityChecks(scene);
    CHECK(find(results, "texel_density")->status == QualityStatus::Warning);
}

TEST_CASE("a face on a slot without a material and a group left out fail", "[native][checks]") {
    NativeScene scene = cleanScene();
    scene.meshes[0].submeshes[0].slot = "nothing";
    scene.instances[0].group = "";
    const auto results = runNativeQualityChecks(scene);
    CHECK(find(results, "materials")->status == QualityStatus::Fail);
    CHECK(find(results, "groups")->status == QualityStatus::Fail);
}

TEST_CASE("a flattened transform fails", "[native][checks]") {
    NativeScene scene = cleanScene();
    scene.instances[0].transform[0] = 0.0;
    CHECK(find(runNativeQualityChecks(scene), "transforms")->status == QualityStatus::Fail);
}

TEST_CASE("the kept measures of a large mesh give the same findings", "[native][checks]") {
    // A prop of many triangles whose faces all lie over each other in the UV square.
    NativeScene scene = cleanScene();
    NativeMesh& prop = scene.meshes[1];
    REQUIRE(prop.submeshes.size() == 1);
    for (Float2& uv : prop.uvs[0])
        uv = {uv.x - std::floor(uv.x), uv.y - std::floor(uv.y)};
    const std::vector<std::uint32_t> once = prop.indices;
    while (prop.indices.size() < 40000)
        prop.indices.insert(prop.indices.end(), once.begin(), once.end());
    prop.submeshes[0].indexCount = static_cast<std::uint32_t>(prop.indices.size());
    setMeshHash(prop);

    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "plynth_kept_measures";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    NativeCheckParams keeping;
    keeping.keptFile = folder / "measures.bin";
    const auto same = [&](const std::vector<QualityCheckResult>& a, const std::vector<QualityCheckResult>& b) {
        REQUIRE(a.size() == b.size());
        for (std::size_t i = 0; i < a.size(); ++i) {
            CHECK(a[i].status == b[i].status);
            CHECK(a[i].message == b[i].message);
            REQUIRE(a[i].findings.size() == b[i].findings.size());
            for (std::size_t k = 0; k < a[i].findings.size(); ++k)
                CHECK(a[i].findings[k].message == b[i].findings[k].message);
        }
    };
    const auto plain = runNativeQualityChecks(scene);
    CHECK(std::any_of(plain.begin(), plain.end(), [](const QualityCheckResult& r) { return r.status != QualityStatus::Pass; }));
    same(runNativeQualityChecks(scene, keeping), plain);
    REQUIRE(std::filesystem::is_regular_file(keeping.keptFile));
    same(runNativeQualityChecks(scene, keeping), plain);
    std::ofstream(keeping.keptFile, std::ios::binary | std::ios::trunc) << "broken";
    same(runNativeQualityChecks(scene, keeping), plain);
    std::filesystem::remove_all(folder);
}

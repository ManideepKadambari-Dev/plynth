#include "optimize/DisplayScene.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <stop_token>

using namespace plynth::app;

namespace {

// A square metre of gentle waves with this many squares along a side, in two material slots.
plynth::NativeMesh waves(std::uint32_t squares)
{
    plynth::NativeMesh mesh;
    mesh.name = "waves";
    mesh.uvs.emplace_back();
    for (std::uint32_t y = 0; y <= squares; ++y) {
        for (std::uint32_t x = 0; x <= squares; ++x) {
            const float u = float(x) / float(squares);
            const float v = float(y) / float(squares);
            mesh.positions.push_back({u, v, 0.02f * std::sin(u * 6.0f) * std::sin(v * 6.0f)});
            mesh.normals.push_back({0.0f, 0.0f, 1.0f});
            mesh.uvs[0].push_back({u, v});
        }
    }
    const std::uint32_t row = squares + 1;
    for (std::uint32_t y = 0; y < squares; ++y) {
        for (std::uint32_t x = 0; x < squares; ++x) {
            const std::uint32_t a = y * row + x;
            for (const std::uint32_t index : {a, a + 1, a + row, a + 1, a + row + 1, a + row})
                mesh.indices.push_back(index);
        }
    }
    const std::uint32_t half = squares / 2 * squares * 6;
    const std::uint32_t all = static_cast<std::uint32_t>(mesh.indices.size());
    mesh.submeshes = {{0, half, "Wood"}, {half, all - half, "Cloth"}};
    plynth::setMeshHash(mesh);
    return mesh;
}

// The waves placed this many times.
plynth::NativeScene scene(std::uint32_t squares, int placed)
{
    plynth::NativeScene out;
    out.meshes.push_back(waves(squares));
    for (int i = 0; i < placed; ++i) {
        plynth::NativeInstance instance;
        instance.transform[12] = 2.0 * i;
        out.instances.push_back(instance);
    }
    return out;
}

}

TEST_CASE("A light model is shown as it is", "[lighter]")
{
    plynth::NativeScene model = scene(20, 1);
    const plynth::NativeScene before = model;
    reduceForDisplay(model, 800);
    CHECK(model == before);
}

TEST_CASE("A heavy model is reduced for display and stays whole", "[lighter]")
{
    plynth::NativeScene model = scene(200, 2);
    const plynth::NativeMesh before = model.meshes[0];
    REQUIRE(plynth::sceneTriangles(model) == 160000);
    reduceForDisplay(model, 50000);
    CHECK(plynth::sceneTriangles(model) <= 50000);
    CHECK(plynth::sceneTriangles(model) > 0);

    const plynth::NativeMesh& mesh = model.meshes[0];
    REQUIRE(mesh.submeshes.size() == 2);
    CHECK(mesh.submeshes[0].slot == "Wood");
    CHECK(mesh.submeshes[1].slot == "Cloth");
    CHECK(mesh.submeshes[0].indexCount + mesh.submeshes[1].indexCount == mesh.indices.size());
    CHECK(mesh.positions.size() < before.positions.size());
    CHECK(mesh.normals.size() == mesh.positions.size());
    REQUIRE(mesh.uvs.size() == 1);
    REQUIRE(mesh.uvs[0].size() == mesh.positions.size());
    CHECK(*std::max_element(mesh.indices.begin(), mesh.indices.end()) == mesh.positions.size() - 1);
    // Every point keeps its own texture place.
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        REQUIRE(mesh.uvs[0][i].x == Catch::Approx(mesh.positions[i].x));
        REQUIRE(mesh.uvs[0][i].y == Catch::Approx(mesh.positions[i].y));
    }
    CHECK(mesh.boundsMin == before.boundsMin);
    CHECK(mesh.boundsMax == before.boundsMax);
}

TEST_CASE("A stopped reduction leaves the model whole", "[lighter]")
{
    plynth::NativeScene model = scene(100, 1);
    const plynth::NativeScene before = model;
    std::stop_source stop;
    stop.request_stop();
    reduceForDisplay(model, 100, stop.get_token());
    CHECK(model == before);
}

TEST_CASE("A model that is not there says so", "[lighter]")
{
    const DisplayLoad load = loadDisplayScene(std::filesystem::path("no-such-folder") / "asset.glb", {});
    CHECK_FALSE(load.status.ok());
    CHECK_FALSE(load.reduced());
}

TEST_CASE("The scaled pictures of assets go to the library's cache", "[lighter]")
{
    const std::filesystem::path library = std::filesystem::path("Library");
    CHECK(assetViewCache(library / "assets" / "items" / "sofa_01") == library / "cache" / "view_textures");
}

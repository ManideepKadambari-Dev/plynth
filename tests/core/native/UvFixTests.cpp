#include "StepTestSupport.h"

#include "native/UvFix.h"

#include <catch2/catch_test_macros.hpp>

namespace plynth {

TEST_CASE("a mesh without UVs gets a map in metres and every triangle has area in it", "[native][uv]") {
    NativeMesh mesh = test::boxMesh({0, 0, 0}, {1, 2, 3}, "Wood");
    mesh.uvs.clear();
    const std::size_t corners = mesh.positions.size();
    const std::size_t triangles = mesh.indices.size() / 3;
    CHECK(nativeuv::fixMeshUvs(mesh) == static_cast<long long>(triangles));
    REQUIRE(mesh.uvs.size() == 1);
    CHECK(mesh.uvs[0].size() == mesh.positions.size());
    CHECK(mesh.positions.size() >= corners);
    CHECK(mesh.indices.size() == triangles * 3);
    // The top face (normal along z) is projected on x and y.
    bool found = false;
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        if (mesh.positions[i].z == 3.0f && mesh.positions[i].x == 1.0f && mesh.positions[i].y == 2.0f) {
            found = found || (mesh.uvs[0][i].x == 1.0f && mesh.uvs[0][i].y == 2.0f);
        }
    }
    CHECK(found);
    CHECK(nativeuv::fixMeshUvs(mesh) == 0);
}

TEST_CASE("triangles whose UVs have no area get new ones and the others stay", "[native][uv]") {
    NativeMesh mesh = test::boxMesh({0, 0, 0}, {1, 1, 1}, "Wood");
    mesh.uvs.clear();
    REQUIRE(nativeuv::fixMeshUvs(mesh) > 0);
    REQUIRE(mesh.uvs.size() == 1);
    const std::vector<std::uint32_t> indicesBefore = mesh.indices;
    // Collapse the UVs of the first triangle's corners.
    for (int k = 0; k < 3; ++k) mesh.uvs[0][mesh.indices[static_cast<std::size_t>(k)]] = {0.5f, 0.5f};
    CHECK(nativeuv::fixMeshUvs(mesh) == 1);
    CHECK(mesh.indices.size() == indicesBefore.size());
    for (std::size_t i = 3; i < mesh.indices.size(); ++i) CHECK(mesh.indices[i] == indicesBefore[i]);
    CHECK(mesh.uvs[0].size() == mesh.positions.size());
}

}

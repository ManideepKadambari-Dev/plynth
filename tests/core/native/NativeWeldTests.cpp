#include "native/NativeWeld.h"

#include <plynth/core/native/MeshBuilder.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace plynth;
using namespace plynth::nativeweld;
using Catch::Approx;

namespace {

// Two triangles in a plane that share the edge from (1, 0, 0) to (0, 1, 0), each with its own vertices.
NativeMesh twoFlatTriangles(float secondNormalZ, float secondU)
{
    NativeMesh mesh;
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}};
    mesh.normals = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}, {0, 0, secondNormalZ}, {0, 0, secondNormalZ}, {0, 0, secondNormalZ}};
    mesh.uvs = {{{0, 0}, {1, 0}, {0, 1}, {1, 0}, {secondU, 1}, {0, 1}}};
    mesh.indices = {0, 1, 2, 3, 4, 5};
    mesh.submeshes = {{0, 6, "Wall"}};
    return mesh;
}

}

TEST_CASE("welding merges vertices that agree on everything and keeps the triangles", "[core][native][weld]") {
    NativeMesh mesh = twoFlatTriangles(1.0f, 1.0f);
    weldVertices(mesh);
    CHECK(mesh.positions.size() == 4);
    CHECK(mesh.normals.size() == 4);
    CHECK(mesh.uvs[0].size() == 4);
    CHECK(mesh.indices.size() == 6);
    CHECK(mesh.submeshes[0].indexCount == 6);
    // Each triangle still lands on its own three places.
    for (std::size_t t = 0; t < 2; ++t) {
        const Float3 a = mesh.positions[mesh.indices[t * 3]];
        const Float3 b = mesh.positions[mesh.indices[t * 3 + 1]];
        const Float3 c = mesh.positions[mesh.indices[t * 3 + 2]];
        CHECK(std::fabs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x)) == Approx(1.0).margin(1e-6));
    }
}

TEST_CASE("welding keeps hard edges and UV seams split", "[core][native][weld]") {
    NativeMesh hard = twoFlatTriangles(-1.0f, 1.0f);
    weldVertices(hard);
    CHECK(hard.positions.size() == 6);

    NativeMesh seam = twoFlatTriangles(1.0f, 1.0f);
    seam.uvs[0][3] = {5, 0};
    seam.uvs[0][5] = {5, 1};
    weldVertices(seam);
    CHECK(seam.positions.size() == 6);
}

TEST_CASE("welding a prism built by the mesh builder keeps its volume and closes it up", "[core][native][weld]") {
    MeshBuilder b;
    b.addPrism({{0, 0}, {4, 0}, {4, 3}, {0, 3}}, {}, 0.0, 2.0, "Wall");
    NativeMesh mesh = b.take("P");
    const std::size_t before = mesh.positions.size();
    weldVertices(mesh);
    CHECK(mesh.positions.size() < before);
    CHECK(meshTriangles(mesh) == 12);
    CHECK(isClosed(mesh));
}

TEST_CASE("a vertex on an open edge splits the triangle there", "[core][native][weld]") {
    NativeMesh mesh;
    // The edge from (2, 0, 0) to (0, 2, 0) of the first triangle has the corner (1, 1, 0) of the second on it.
    mesh.positions = {{0, 0, 0}, {2, 0, 0}, {0, 2, 0}, {2, 0, 0}, {2, 2, 0}, {1, 1, 0}};
    mesh.normals.assign(6, {0, 0, 1});
    mesh.uvs = {{{0, 0}, {2, 0}, {0, 2}, {2, 0}, {2, 2}, {1, 1}}};
    mesh.indices = {0, 1, 2, 3, 4, 5};
    mesh.submeshes = {{0, 6, "Wall"}};
    CHECK_FALSE(healTJunctions(mesh));
    CHECK(mesh.indices.size() == 9);
    CHECK(mesh.submeshes[0].indexCount == 9);
    CHECK(mesh.positions.size() == 7);
    CHECK(mesh.normals.size() == 7);
    CHECK(mesh.uvs[0].size() == 7);
    // The new corner sits at the vertex, with the UV halfway along the edge.
    CHECK(mesh.positions.back() == (Float3{1, 1, 0}));
    CHECK(mesh.uvs[0].back().x == Approx(1.0));
    CHECK(mesh.uvs[0].back().y == Approx(1.0));
}

TEST_CASE("a closed mesh is left alone by the T junction healing", "[core][native][weld]") {
    MeshBuilder b;
    b.addPrism({{0, 0}, {1, 0}, {1, 1}, {0, 1}}, {}, 0.0, 1.0, "Wall");
    NativeMesh mesh = b.take("P");
    CHECK(healTJunctions(mesh));
    CHECK(meshTriangles(mesh) == 12);
}

TEST_CASE("smoothing averages normals over gentle edges and keeps sharp ones", "[core][native][weld]") {
    // A roof of two triangles that meet at 10 degrees and a wall that meets one of them at 90 degrees.
    const float s = std::sin(0.17453292f), c = std::cos(0.17453292f);
    NativeMesh mesh;
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}};
    mesh.normals = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}, {s, 0, c}, {s, 0, c}, {s, 0, c}};
    mesh.uvs = {{{0, 0}, {1, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 1}}};
    mesh.indices = {0, 1, 2, 3, 4, 5};
    mesh.submeshes = {{0, 6, "Roof"}};
    smoothNormals(mesh, [](std::size_t) { return true; }, 35.0 * 3.14159265358979 / 180.0);
    // The two triangles are coplanar here, so every normal is the plane's.
    for (const Float3& n : mesh.normals) CHECK(n.z == Approx(1.0).margin(1e-5));

    NativeMesh sharp = mesh;
    sharp.positions[4] = {1, 0, 1};
    sharp.positions[5] = {0, 0, 1};
    sharp.positions[3] = {1, 0, 0};
    smoothNormals(sharp, [](std::size_t) { return true; }, 35.0 * 3.14159265358979 / 180.0);
    // The wall triangle keeps its own normal at the shared corner.
    const std::uint32_t wallCorner = sharp.indices[3];
    CHECK(std::fabs(sharp.normals[wallCorner].z) < 0.2f);
}

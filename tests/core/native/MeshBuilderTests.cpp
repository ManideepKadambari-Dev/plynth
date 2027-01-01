#include <plynth/core/native/MeshBuilder.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <map>
#include <tuple>

using namespace plynth;
using Catch::Approx;

namespace {

// The volume a closed mesh holds, positive when its faces point outward.
double signedVolume(const NativeMesh& mesh)
{
    double total = 0.0;
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const Float3 a = mesh.positions[mesh.indices[i]];
        const Float3 b = mesh.positions[mesh.indices[i + 1]];
        const Float3 c = mesh.positions[mesh.indices[i + 2]];
        total += a.x * (b.y * c.z - b.z * c.y) - a.y * (b.x * c.z - b.z * c.x) + a.z * (b.x * c.y - b.y * c.x);
    }
    return total / 6.0;
}

// The area of the mesh's triangles that look along +z or -z, with the sign of where they look.
double flatArea(const NativeMesh& mesh, double z, bool up)
{
    double total = 0.0;
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const Float3 a = mesh.positions[mesh.indices[i]];
        const Float3 b = mesh.positions[mesh.indices[i + 1]];
        const Float3 c = mesh.positions[mesh.indices[i + 2]];
        if (std::fabs(a.z - z) > 1e-6 || std::fabs(b.z - z) > 1e-6 || std::fabs(c.z - z) > 1e-6) continue;
        const double cross = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        if ((cross > 0.0) == up) total += std::fabs(cross) / 2.0;
    }
    return total;
}

// True when every edge of the mesh is shared by exactly two triangles that run opposite ways.
bool closed(const NativeMesh& mesh)
{
    using Key = std::tuple<long long, long long, long long>;
    const auto key = [](const Float3& p) {
        return Key{std::llround(p.x * 1e4), std::llround(p.y * 1e4), std::llround(p.z * 1e4)};
    };
    std::map<std::pair<Key, Key>, int> edges;
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        for (std::size_t k = 0; k < 3; ++k) {
            const Key from = key(mesh.positions[mesh.indices[i + k]]);
            const Key to = key(mesh.positions[mesh.indices[i + (k + 1) % 3]]);
            ++edges[{from, to}];
        }
    }
    for (const auto& [edge, count] : edges) {
        if (count != 1) return false;
        const auto back = edges.find({edge.second, edge.first});
        if (back == edges.end() || back->second != 1) return false;
    }
    return true;
}

const std::vector<Vec2> kSquare{{0, 0}, {4, 0}, {4, 3}, {0, 3}};

}

TEST_CASE("a prism is closed, outward and holds area times height", "[core][native][mesh]") {
    MeshBuilder b;
    b.addPrism(kSquare, {}, 1.0, 3.0, "Wall");
    const NativeMesh mesh = b.take("P");
    CHECK(mesh.name == "P");
    CHECK(meshTriangles(mesh) == 12);
    CHECK(closed(mesh));
    CHECK(signedVolume(mesh) == Approx(24.0));
    REQUIRE(mesh.submeshes.size() == 1);
    CHECK(mesh.submeshes[0].slot == "Wall");
    CHECK(mesh.submeshes[0].indexCount == 36);
    CHECK(mesh.normals.size() == mesh.positions.size());
    CHECK(mesh.uvs.empty());
    CHECK(b.empty());
}

TEST_CASE("a clockwise outline gives the same solid", "[core][native][mesh]") {
    MeshBuilder b;
    b.addPrism({kSquare.rbegin(), kSquare.rend()}, {}, 0.0, 1.0, "Wall");
    const NativeMesh mesh = b.take("P");
    CHECK(closed(mesh));
    CHECK(signedVolume(mesh) == Approx(12.0));
}

TEST_CASE("a prism with a hole holds less and keeps the hole open", "[core][native][mesh]") {
    MeshBuilder b;
    const std::vector<Vec2> hole{{1, 1}, {1, 2}, {2, 2}, {2, 1}};
    b.addPrism(kSquare, {hole}, 0.0, 2.0, "Cap", "Side");
    const NativeMesh mesh = b.take("P");
    CHECK(closed(mesh));
    CHECK(signedVolume(mesh) == Approx(22.0));
    CHECK(flatArea(mesh, 2.0, true) == Approx(11.0));
    CHECK(flatArea(mesh, 0.0, false) == Approx(11.0));
    REQUIRE(mesh.submeshes.size() == 2);
    CHECK(mesh.submeshes[0].slot == "Cap");
    CHECK(mesh.submeshes[1].slot == "Side");
}

TEST_CASE("a prism with no height or no area adds nothing", "[core][native][mesh]") {
    MeshBuilder b;
    b.addPrism(kSquare, {}, 1.0, 1.0, "Wall");
    b.addPrism({{0, 0}, {1, 0}, {2, 0}}, {}, 0.0, 1.0, "Wall");
    CHECK(b.empty());
}

TEST_CASE("a concave face is filled exactly and faces the way its outline runs", "[core][native][mesh]") {
    MeshBuilder b;
    // An L shape of area 4 on the plane z = 2, anticlockwise seen from above.
    b.addFace({{0, 0, 2}, {3, 0, 2}, {3, 1, 2}, {1, 1, 2}, {1, 2, 2}, {0, 2, 2}}, {}, "Floor");
    const NativeMesh mesh = b.take("F");
    CHECK(flatArea(mesh, 2.0, true) == Approx(4.0));
    CHECK(flatArea(mesh, 2.0, false) == Approx(0.0).margin(1e-9));
    for (const Float3& n : mesh.normals) CHECK(n.z == Approx(1.0));
}

TEST_CASE("a face with two holes loses their area", "[core][native][mesh]") {
    MeshBuilder b;
    const std::vector<Vec3> outline{{0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0}};
    const std::vector<Vec3> holeA{{1, 1, 0}, {1, 3, 0}, {3, 3, 0}, {3, 1, 0}};
    const std::vector<Vec3> holeB{{5, 5, 0}, {5, 8, 0}, {8, 8, 0}, {8, 5, 0}};
    b.addFace(outline, {holeA, holeB}, "Floor");
    const NativeMesh mesh = b.take("F");
    CHECK(flatArea(mesh, 0.0, true) == Approx(100.0 - 4.0 - 9.0));
}

TEST_CASE("a vertical face points the way its outline runs", "[core][native][mesh]") {
    MeshBuilder b;
    b.addFace({{0, 0, 0}, {2, 0, 0}, {2, 0, 2}, {0, 0, 2}}, {}, "Wall");
    const NativeMesh mesh = b.take("F");
    REQUIRE(!mesh.normals.empty());
    // Anticlockwise seen from -y means the face looks toward -y.
    CHECK(mesh.normals[0].y == Approx(-1.0));
}

TEST_CASE("slots keep the order they were first used in", "[core][native][mesh]") {
    MeshBuilder b;
    b.addTriangles({{0, 0, 0}, {1, 0, 0}, {0, 1, 0}}, "Roof");
    b.addTriangles({{0, 0, 1}, {1, 0, 1}, {0, 1, 1}}, "Wall");
    b.addTriangles({{0, 0, 2}, {1, 0, 2}, {0, 1, 2}}, "Roof");
    const NativeMesh mesh = b.take("S");
    REQUIRE(mesh.submeshes.size() == 2);
    CHECK(mesh.submeshes[0].slot == "Roof");
    CHECK(mesh.submeshes[0].indexCount == 6);
    CHECK(mesh.submeshes[1].slot == "Wall");
    CHECK(mesh.submeshes[1].firstIndex == 6);
}

TEST_CASE("UVs given for some points are kept and the gaps are zero or NaN as asked", "[core][native][mesh]") {
    MeshBuilder b;
    b.addTrianglesUv({{0, 0, 0}, {1, 0, 0}, {0, 1, 0}}, {{0, 0}, {1, 0}, {0, 1}}, "A");
    b.addTriangles({{0, 0, 1}, {1, 0, 1}, {0, 1, 1}}, "A");
    MeshBuilder c = b;
    const NativeMesh zero = b.take("Z");
    REQUIRE(zero.uvs.size() == 1);
    REQUIRE(zero.uvs[0].size() == 6);
    CHECK(zero.uvs[0][1].x == Approx(1.0));
    CHECK(zero.uvs[0][4].x == Approx(0.0));
    const NativeMesh gaps = c.takeKeepingUvGaps("G");
    CHECK(std::isnan(gaps.uvs[0][4].x));
    CHECK_FALSE(std::isnan(gaps.uvs[0][2].y));
}

TEST_CASE("a sweep of a square along a line is a closed box", "[core][native][mesh]") {
    Sweep sweep;
    const auto ring = [](double x) {
        return std::vector<Vec3>{{x, -0.5, -0.5}, {x, 0.5, -0.5}, {x, 0.5, 0.5}, {x, -0.5, 0.5}};
    };
    sweep.sections = {ring(0.0), ring(3.0)};
    MeshBuilder b;
    b.addSweep(sweep, "Trim");
    const NativeMesh mesh = b.take("S");
    CHECK(closed(mesh));
    CHECK(signedVolume(mesh) == Approx(3.0));
    REQUIRE(mesh.uvs.size() == 1);
    CHECK(mesh.uvs[0].size() == mesh.positions.size());
}

TEST_CASE("a closed sweep has no caps", "[core][native][mesh]") {
    Sweep sweep;
    sweep.closed = true;
    // Each profile stands across the path (along the line out from the middle of the square), so no face is flat.
    const auto ring = [](double x, double y) {
        const double length = std::hypot(x - 2.0, y - 2.0);
        const double dx = 0.1 * (x - 2.0) / length;
        const double dy = 0.1 * (y - 2.0) / length;
        return std::vector<Vec3>{{x - dx, y - dy, 0.0}, {x + dx, y + dy, 0.0}, {x + dx, y + dy, 0.2}, {x - dx, y - dy, 0.2}};
    };
    sweep.sections = {ring(0, 0), ring(4, 0), ring(4, 4), ring(0, 4)};
    MeshBuilder b;
    b.addSweep(sweep, "Trim");
    const NativeMesh mesh = b.take("S");
    CHECK(meshTriangles(mesh) == 4 * 4 * 2);
}

TEST_CASE("a part adds its prisms, faces and sweeps", "[core][native][mesh]") {
    BuildPart part;
    part.object = "f1_dk1_Deck";
    PartPrism prism;
    prism.outline = kSquare;
    prism.bottom = 0.0;
    prism.top = 0.1;
    prism.slot = "Deck";
    part.prisms.push_back(prism);
    PartFace face;
    face.outline = {{0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}};
    face.slot = "Frame";
    part.faces.push_back(face);
    MeshBuilder b;
    b.addPart(part);
    const NativeMesh mesh = b.take("D");
    CHECK(meshTriangles(mesh) == 12 + 2);
    REQUIRE(mesh.submeshes.size() == 2);
}

TEST_CASE("moving a mesh to its pivot gives equal meshes equal hashes and a matrix that puts it back", "[core][native][mesh]") {
    const auto make = [](double dx) {
        MeshBuilder b;
        std::vector<Vec2> outline;
        for (const Vec2& p : kSquare) outline.push_back({p.x + dx, p.y});
        b.addPrism(outline, {}, 0.0, 1.0, "Wall");
        return b.take("P");
    };
    NativeMesh a = make(0.0);
    NativeMesh c = make(10.0);
    const NativeMatrix ma = moveMeshToPivot(a, {0.0, 0.0, 0.0});
    const NativeMatrix mc = moveMeshToPivot(c, {10.0, 0.0, 0.0});
    setMeshHash(a);
    setMeshHash(c);
    CHECK(a.hash == c.hash);
    CHECK(ma[12] == Approx(0.0));
    CHECK(mc[12] == Approx(10.0));

    NativeMesh turned = make(0.0);
    const NativeMatrix m = moveMeshToPivot(turned, {1.0, 2.0, 0.0}, 3.14159265358979 / 2.0);
    // The corner (4, 0) relative to (1, 2) is (3, -2); turned back by 90 degrees it is (-2, -3) and the matrix restores it.
    bool found = false;
    for (const Float3& p : turned.positions) {
        const double x = m[0] * p.x + m[4] * p.y + m[12];
        const double y = m[1] * p.x + m[5] * p.y + m[13];
        if (std::fabs(x - 4.0) < 1e-4 && std::fabs(y - 0.0) < 1e-4) found = true;
    }
    CHECK(found);
}

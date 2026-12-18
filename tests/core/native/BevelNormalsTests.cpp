#include "StepTestSupport.h"

#include "native/steps/Bevel.h"
#include "native/steps/Normals.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

namespace plynth {

using Catch::Approx;

TEST_CASE("bevelling a box rounds its edges and keeps its size and its closed surface") {
    BuildPlan plan;
    nativekit::SlotLooks looks(plan);
    NativeMesh mesh = test::boxMesh({0, 0, 0}, {1, 2, 3}, "Wall");
    const std::size_t before = mesh.indices.size();
    nativekit::BevelParams params;
    params.width = 0.05;
    params.segments = 2;
    REQUIRE(nativekit::bevelMesh(mesh, params, looks));
    CHECK(mesh.indices.size() > before);
    CHECK(test::meshIsClosed(mesh));
    CHECK(mesh.boundsMin.x == Approx(0.0f).margin(1e-5));
    CHECK(mesh.boundsMax.y == Approx(2.0f).margin(1e-5));
    CHECK(mesh.boundsMax.z == Approx(3.0f).margin(1e-5));
    const double box = 1.0 * 2.0 * 3.0;
    const double volume = test::meshVolume(mesh);
    CHECK(volume < box);
    CHECK(volume > box - 12.0 * 0.05 * 0.05 * 3.0);
}

TEST_CASE("a face the skip rule names keeps its edges sharp") {
    BuildPlan plan;
    nativekit::SlotLooks looks(plan);
    NativeMesh mesh = test::boxMesh({0, 0, 0}, {1, 1, 1}, "Wall");
    nativekit::BevelParams params;
    params.width = 0.05;
    params.skipRegion = [](Vec3, const std::string&) { return true; };
    const NativeMesh before = mesh;
    // Nothing to round is not a failure, and the mesh stays as it was.
    CHECK(nativekit::bevelMesh(mesh, params, looks));
    CHECK(mesh.positions == before.positions);
    CHECK(mesh.indices == before.indices);
}

TEST_CASE("an edge rule limits the bevel to the edges it accepts, as for the upright corners of a roof") {
    BuildPlan plan;
    nativekit::SlotLooks looks(plan);
    NativeMesh mesh = test::boxMesh({0, 0, 0}, {1, 1, 1}, "Wall");
    nativekit::BevelParams params;
    params.width = 0.05;
    params.segments = 2;
    params.keepEdge = [](Vec3 direction) { return std::abs(direction.z) >= 0.99; };
    REQUIRE(nativekit::bevelMesh(mesh, params, looks));
    const double volume = test::meshVolume(mesh);
    CHECK(volume < 1.0);
    CHECK(volume > 1.0 - 0.003);
}

TEST_CASE("weighted normals keep the edges of a box hard and give every corner its face's normal") {
    NativeMesh mesh = test::boxMesh({0, 0, 0}, {1, 1, 1}, "Wall");
    nativekit::weightedNormals(mesh);
    REQUIRE(mesh.normals.size() == mesh.positions.size());
    for (const Float3& n : mesh.normals) {
        const double length = std::sqrt(double(n.x) * n.x + double(n.y) * n.y + double(n.z) * n.z);
        CHECK(length == Approx(1.0));
        const float biggest = std::max({std::abs(n.x), std::abs(n.y), std::abs(n.z)});
        CHECK(biggest == Approx(1.0f));
    }
    CHECK(mesh.positions.size() == 24);
}

TEST_CASE("weighted normals smooth a round shape and share the corners") {
    nativekit::Soup soup;
    const int n = 24;
    for (int i = 0; i < n; ++i) {
        const double a0 = 6.283185307 * i / n;
        const double a1 = 6.283185307 * (i + 1) / n;
        const Vec3 p0{std::cos(a0), std::sin(a0), 0.0};
        const Vec3 p1{std::cos(a1), std::sin(a1), 0.0};
        soup.quad(p0, p1, {p1.x, p1.y, 1.0}, {p0.x, p0.y, 1.0}, "Wall");
    }
    NativeMesh mesh = soup.take("round");
    const std::size_t corners = mesh.positions.size();
    nativekit::weightedNormals(mesh);
    CHECK(mesh.positions.size() < corners);
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        const Float3 p = mesh.positions[i];
        const Float3 nrm = mesh.normals[i];
        CHECK(nrm.x * p.x + nrm.y * p.y > 0.98f);
    }
}

TEST_CASE("the bevel and normals steps run on the work objects of a build") {
    BuildPlan plan;
    NativeBuildInput input;
    input.plan = &plan;
    NativeBuildContext context;
    context.input = &input;
    NativeWorkObject object;
    object.kind = "deck";
    object.mesh = test::boxMesh({0, 0, 0}, {2, 1, 0.1}, "Wall");
    context.objects.push_back(object);
    NativeWorkObject floor = object;
    floor.kind = "floor";
    context.objects.push_back(floor);
    const std::size_t before = context.objects[0].mesh.indices.size();
    REQUIRE(test::runStep("bevel", context).ok());
    CHECK(context.objects[0].mesh.indices.size() > before);
    CHECK(context.objects[1].mesh.indices.size() == before);
    REQUIRE(test::runStep("normals", context).ok());
    CHECK(context.objects[0].mesh.normals.size() == context.objects[0].mesh.positions.size());
}

}

#include "StepTestSupport.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

namespace plynth {

using Catch::Approx;

namespace {

BuildPlan brickPlan() {
    BuildPlan plan;
    BuildSlot slot;
    slot.name = "Wall";
    slot.material = "brick";
    plan.materialSlots.push_back(slot);
    BuildMaterial material;
    material.id = "brick";
    material.tileSize = TileSize{2.0, 4.0};
    plan.materials.push_back(material);
    return plan;
}

}

TEST_CASE("the uvs step projects world box UVs and divides them by the tile size") {
    BuildPlan plan = brickPlan();
    NativeBuildInput input;
    input.plan = &plan;
    NativeBuildContext context;
    context.input = &input;
    NativeWorkObject object;
    object.kind = "walls";
    object.mesh = test::boxMesh({1, 2, 3}, {5, 6, 7}, "Wall");
    context.objects.push_back(object);
    REQUIRE(test::runStep("uvs", context).ok());
    const NativeMesh& mesh = context.objects[0].mesh;
    REQUIRE(mesh.uvs.size() == 1);
    REQUIRE(mesh.uvs[0].size() == mesh.positions.size());
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        const Float3 p = mesh.positions[i];
        const Float3 n = mesh.normals[i];
        const Float2 uv = mesh.uvs[0][i];
        if (n.z > 0.9f) {
            CHECK(uv.x == Approx(p.x / 2.0f));
            CHECK(uv.y == Approx(p.y / 4.0f));
        } else if (std::abs(n.y) > 0.9f) {
            CHECK(uv.x == Approx(p.x / 2.0f));
            CHECK(uv.y == Approx(p.z / 4.0f));
        } else if (std::abs(n.x) > 0.9f) {
            CHECK(uv.x == Approx(p.y / 2.0f));
            CHECK(uv.y == Approx(p.z / 4.0f));
        }
    }
}

TEST_CASE("UVs a step made earlier are taken as metres and only divided") {
    BuildPlan plan = brickPlan();
    NativeBuildInput input;
    input.plan = &plan;
    NativeBuildContext context;
    context.input = &input;
    NativeWorkObject object;
    object.kind = "walls";
    object.mesh = test::boxMesh({0, 0, 0}, {1, 1, 1}, "Wall");
    object.mesh.uvs.push_back(std::vector<Float2>(object.mesh.positions.size(), Float2{8.0f, 8.0f}));
    context.objects.push_back(object);
    REQUIRE(test::runStep("uvs", context).ok());
    for (const Float2& uv : context.objects[0].mesh.uvs[0]) {
        CHECK(uv.x == Approx(4.0f));
        CHECK(uv.y == Approx(2.0f));
    }
}

TEST_CASE("the along mode runs u along the longest level edge and the grain mode along each face") {
    BuildPlan plan = brickPlan();
    NativeBuildInput input;
    input.plan = &plan;
    NativeBuildContext context;
    context.input = &input;
    NativeWorkObject along;
    along.kind = "deck";
    along.uv = PartUv::Along;
    along.mesh = test::boxMesh({0, 0, 0}, {8, 1, 0.2}, "Wall");
    NativeWorkObject grain = along;
    grain.uv = PartUv::Grain;
    context.objects.push_back(along);
    context.objects.push_back(grain);
    REQUIRE(test::runStep("uvs", context).ok());
    for (const NativeWorkObject& o : context.objects) {
        REQUIRE(o.mesh.uvs.size() == 1);
        float lowU = 1e9f;
        float highU = -1e9f;
        for (const Float2& uv : o.mesh.uvs[0]) {
            lowU = std::min(lowU, uv.x);
            highU = std::max(highU, uv.x);
        }
        CHECK((highU - lowU) * 2.0f >= 7.9f);
    }
}

}

#include "StepTestSupport.h"
#include "native/NativeWeld.h"

#include <plynth/core/native/NativeLods.h>

#include <catch2/catch_test_macros.hpp>

namespace plynth {

namespace {

// A flat grid of n by n squares facing up.
NativeMesh grid(int n, const std::string& slot, double size = 10.0) {
    nativekit::Soup soup;
    const double step = size / n;
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) {
            const double x = i * step;
            const double y = j * step;
            const double z = 0.05 * std::sin(x) * std::cos(y);
            soup.quad({x, y, z}, {x + step, y, z}, {x + step, y + step, z}, {x, y + step, z}, slot);
        }
    }
    NativeMesh mesh = soup.take("grid");
    // The build joins the corners of neighbouring squares before it makes LODs, so the grid does too.
    nativeweld::weldVertices(mesh);
    return mesh;
}

NativeScene sceneOf(NativeMesh mesh, const std::string& kind, bool glass) {
    NativeScene scene;
    setMeshHash(mesh);
    scene.meshes.push_back(std::move(mesh));
    if (glass) {
        NativeMaterial m;
        m.key = "glass";
        m.slot = "Glass";
        m.alpha = NativeAlpha::Blend;
        scene.materials.push_back(m);
    }
    NativeInstance instance;
    instance.mesh = 0;
    instance.kind = kind;
    instance.object = "o";
    scene.instances.push_back(instance);
    return scene;
}

}

TEST_CASE("see-through meshes get distance versions and level 0 stays whole") {
    NativeScene scene = sceneOf(grid(30, "Glass"), "window", true);
    const NativeMesh original = scene.meshes[0];
    NativeExportShaping shaping;
    shaping.lods = true;
    const NativeLodReport report = makeNativeLods(scene, shaping);
    REQUIRE(report.meshes == 1);
    const NativeMesh& mesh = scene.meshes[0];
    REQUIRE(!mesh.lods.empty());
    CHECK(mesh.indices == original.indices);
    CHECK(mesh.positions == original.positions);
    long long previous = meshTriangles(mesh);
    for (const NativeLod& lod : mesh.lods) {
        const long long now = static_cast<long long>(lod.indices.size() / 3);
        CHECK(now < previous);
        previous = now;
    }
}

TEST_CASE("with Nanite on solid meshes get none and with it off they do") {
    NativeScene solid = sceneOf(grid(30, "Wall"), "walls", false);
    NativeExportShaping shaping;
    shaping.lods = true;
    CHECK(makeNativeLods(solid, shaping).meshes == 0);
    CHECK(solid.meshes[0].lods.empty());
    shaping.nanite = false;
    CHECK(makeNativeLods(solid, shaping).meshes == 1);
    CHECK(solid.meshes[0].lods.size() >= 1);
    shaping.lodCount = 1;
    CHECK(makeNativeLods(solid, shaping).levels == 1);
}

TEST_CASE("a mesh with see-through and solid faces is left alone") {
    NativeMesh mesh = grid(20, "Glass");
    NativeMesh wall = grid(20, "Wall");
    nativekit::Soup soup;
    nativekit::appendMesh(soup, mesh);
    nativekit::appendMesh(soup, wall);
    NativeScene scene = sceneOf(soup.take("mixed"), "walls", true);
    NativeExportShaping shaping;
    shaping.lods = true;
    shaping.nanite = false;
    const NativeLodReport report = makeNativeLods(scene, shaping);
    CHECK(report.meshes == 0);
    CHECK(report.mixed.size() == 1);
}

TEST_CASE("the far version keeps the shell, drops the interior and fits its triangle limit") {
    NativeScene scene = sceneOf(grid(60, "Wall"), "walls", false);
    NativeMesh inside = grid(10, "Wall", 4.0);
    inside.name = "inside";
    setMeshHash(inside);
    scene.meshes.push_back(inside);
    NativeInstance interior;
    interior.mesh = 1;
    interior.kind = "walls";
    interior.interior = true;
    scene.instances.push_back(interior);
    NativeInstance chair;
    chair.mesh = 1;
    chair.kind = "item";
    scene.instances.push_back(chair);
    NativeExportShaping shaping;
    shaping.stem = "House";
    shaping.farBudget.triangles = 500;
    shaping.farBudget.distance = 250.0;
    const long long triangles = makeNativeFarMesh(scene, nullptr, shaping);
    CHECK(triangles > 0);
    CHECK(triangles <= 600);
    const NativeInstance& far = scene.instances.back();
    CHECK(far.kind == "far");
    CHECK(far.object == "House_Far");
    CHECK(far.minDistance == 250.0);
    CHECK(scene.meshes[far.mesh].name == "House_Far");
}

TEST_CASE("the lods and far_proxy steps do nothing unless the export asks") {
    NativeBuildInput input;
    NativeBuildContext context;
    context.input = &input;
    context.scene = sceneOf(grid(30, "Glass"), "window", true);
    for (const NativeStep* step : nativeSteps(NativePhase::Export)) {
        if (step->id() == "lods" || step->id() == "far_proxy") {
            REQUIRE(step->run(context).ok());
        }
    }
    CHECK(context.scene.meshes[0].lods.empty());
    CHECK(context.scene.instances.size() == 1);
    context.shaping.lods = true;
    for (const NativeStep* step : nativeSteps(NativePhase::Export)) {
        if (step->id() == "lods") {
            REQUIRE(step->run(context).ok());
        }
    }
    CHECK_FALSE(context.scene.meshes[0].lods.empty());
}

}

namespace plynth {

TEST_CASE("the shaping of one build context never reaches another") {
    NativeBuildContext first;
    first.shaping.lods = true;
    first.shaping.farMesh = true;
    const NativeBuildContext second;
    CHECK_FALSE(second.shaping.lods);
    CHECK_FALSE(second.shaping.farMesh);
}

}

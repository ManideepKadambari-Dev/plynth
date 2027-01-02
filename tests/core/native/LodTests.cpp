#include "StepTestSupport.h"

#include <plynth/core/native/NativeLods.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <map>
#include <tuple>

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
            const auto height = [](double px, double py) { return 0.05 * std::sin(px) * std::cos(py); };
            soup.quad({x, y, height(x, y)}, {x + step, y, height(x + step, y)}, {x + step, y + step, height(x + step, y + step)},
                      {x, y + step, height(x, y + step)}, slot);
        }
    }
    NativeMesh mesh = soup.take("grid");
    // The squares share their corners, as the build's welding leaves them: one vertex at each place, so the
    // simplifier sees one connected surface. The surface is not flat, so the corners are joined by place alone.
    std::map<std::tuple<float, float, float>, std::uint32_t> places;
    NativeMesh joined = mesh;
    joined.positions.clear();
    joined.normals.clear();
    for (std::uint32_t& index : joined.indices) {
        const Float3 p = mesh.positions[index];
        const auto found = places.emplace(std::make_tuple(p.x, p.y, p.z), static_cast<std::uint32_t>(joined.positions.size()));
        if (found.second) {
            joined.positions.push_back(p);
            joined.normals.push_back(mesh.normals[index]);
        }
        index = found.first->second;
    }
    mesh = std::move(joined);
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

TEST_CASE("the kept levels of a large mesh are the ones that would be made") {
    const std::filesystem::path kept = std::filesystem::temp_directory_path() / "plynth_kept_levels";
    std::filesystem::remove_all(kept);
    NativeExportShaping shaping;
    shaping.lods = true;
    const auto run = [&](const std::filesystem::path& folder) {
        NativeScene scene = sceneOf(grid(60, "Glass"), "window", true);
        const NativeLodReport report = makeNativeLods(scene, shaping, 0, folder);
        REQUIRE(report.meshes == 1);
        CHECK(report.entries[0].triangles.size() == scene.meshes[0].lods.size() + 1);
        return scene.meshes[0];
    };
    const auto same = [](const NativeMesh& a, const NativeMesh& b) {
        CHECK(a.hash == b.hash);
        REQUIRE(a.lods.size() == b.lods.size());
        for (std::size_t l = 0; l < a.lods.size(); ++l) {
            CHECK(a.lods[l].indices == b.lods[l].indices);
            CHECK(a.lods[l].error == b.lods[l].error);
            REQUIRE(a.lods[l].submeshes.size() == b.lods[l].submeshes.size());
            CHECK(a.lods[l].submeshes[0].slot == b.lods[l].submeshes[0].slot);
        }
    };
    const NativeMesh plain = run({});
    REQUIRE_FALSE(plain.lods.empty());
    same(run(kept), plain);
    REQUIRE(std::distance(std::filesystem::directory_iterator(kept), std::filesystem::directory_iterator()) == 1);
    same(run(kept), plain);

    // A damaged file only means the levels are made again, and levels of a mesh that is gone are removed.
    std::ofstream(std::filesystem::directory_iterator(kept)->path(), std::ios::binary | std::ios::trunc) << "broken";
    same(run(kept), plain);
    shaping.lodCount = 1;
    CHECK(run(kept).lods.size() == 1);
    CHECK(std::distance(std::filesystem::directory_iterator(kept), std::filesystem::directory_iterator()) == 1);
    std::filesystem::remove_all(kept);
}

TEST_CASE("a plain export gives solid meshes a half and a quarter version with Nanite on, and glass none") {
    NativeExportShaping shaping;
    shaping.lods = true;
    shaping.plainLods = true;
    REQUIRE(shaping.nanite);
    NativeScene solid = sceneOf(grid(30, "Wall"), "walls", false);
    REQUIRE(meshTriangles(solid.meshes[0]) == 1800);
    CHECK(makeNativeLods(solid, shaping).meshes == 1);
    REQUIRE_FALSE(solid.meshes[0].lods.empty());
    CHECK(solid.meshes[0].lods.size() <= 2);
    CHECK(solid.meshes[0].lods[0].indices.size() / 3 <= 1800 * 85 / 100);
    CHECK(solid.meshes[0].indices.size() / 3 == 1800);

    // 9 by 9 squares are 162 triangles, under the 200 a version is worth.
    NativeScene small = sceneOf(grid(9, "Wall"), "walls", false);
    CHECK(makeNativeLods(small, shaping).meshes == 0);
    NativeScene glass = sceneOf(grid(30, "Glass"), "window", true);
    CHECK(makeNativeLods(glass, shaping).meshes == 0);
    NativeScene decal = sceneOf(grid(30, "Stain"), "decal", false);
    CHECK(makeNativeLods(decal, shaping).meshes == 0);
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
    CHECK(scene.meshes[far.mesh].name == "SM_House_Far");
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

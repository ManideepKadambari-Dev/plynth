#include "NativeTestScenes.h"

#include <plynth/core/native/NativeOverlap.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace plynth;
using Catch::Approx;

namespace {

NativeScene twoSquares(double zA, double zB, double offsetB, bool flipB)
{
    NativeScene scene;
    NativeMesh a = testscenes::gridMesh("a", 1, 2.0f, "a");
    NativeMesh b = testscenes::gridMesh("b", 1, 2.0f, "b");
    if (flipB) {
        for (std::size_t i = 0; i + 2 < b.indices.size(); i += 3) std::swap(b.indices[i + 1], b.indices[i + 2]);
    }
    scene.meshes = {a, b};
    NativeInstance ia;
    ia.mesh = 0;
    ia.object = "floor_a";
    ia.kind = "floor";
    ia.transform[14] = zA;
    NativeInstance ib;
    ib.mesh = 1;
    ib.object = "thresh_b";
    ib.kind = "thresholds";
    ib.transform[12] = offsetB;
    ib.transform[14] = zB;
    scene.instances = {ia, ib};
    return scene;
}

}

TEST_CASE("two parts with faces in one plane that overlap are reported", "[core][native][overlap]") {
    const OverlapReport report = findOverlaps(twoSquares(1.0, 1.0, 1.0, false));
    REQUIRE(report.pairs.size() == 1);
    CHECK(report.pairs[0].area == Approx(2.0).margin(1e-6));
    CHECK(report.pairs[0].horizontal);
    CHECK(report.pairs[0].height == Approx(1.0));
}

TEST_CASE("faces that only touch, differ in height or face apart are not overlaps", "[core][native][overlap]") {
    CHECK(findOverlaps(twoSquares(1.0, 1.0, 2.0, false)).pairs.empty());
    CHECK(findOverlaps(twoSquares(1.0, 1.01, 0.0, false)).pairs.empty());
    CHECK(findOverlaps(twoSquares(1.0, 1.0, 0.0, true)).pairs.empty());
}

TEST_CASE("faces of one part never count against themselves", "[core][native][overlap]") {
    NativeScene scene = twoSquares(1.0, 1.0, 0.0, false);
    scene.instances[1].object = "floor_a";
    scene.instances[1].mesh = 0;
    scene.instances.erase(scene.instances.begin() + 1);
    CHECK(findOverlaps(scene).pairs.empty());
}

TEST_CASE("items are left out of the check and the bounds mark where faces overlap", "[core][native][overlap]") {
    NativeScene scene = twoSquares(1.0, 1.0, 1.0, false);
    const OverlapReport both = findOverlaps(scene);
    REQUIRE(both.pairs.size() == 1);
    CHECK(both.pairs[0].bounds[2] == Approx(1.0));
    CHECK(both.pairs[0].bounds[5] == Approx(1.0));
    CHECK(both.pairs[0].bounds[3] > both.pairs[0].bounds[0]);
    scene.instances[1].kind = "item";
    CHECK(findOverlaps(scene).pairs.empty());
}

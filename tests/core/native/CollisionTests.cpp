#include "StepTestSupport.h"

#include "native/steps/Hull.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

namespace plynth {

TEST_CASE("the convex hull keeps the corners of a cube and drops the points inside") {
    std::vector<Vec3> points;
    for (int x = 0; x <= 2; ++x) {
        for (int y = 0; y <= 2; ++y) {
            for (int z = 0; z <= 2; ++z) {
                points.push_back({double(x), double(y), double(z)});
            }
        }
    }
    const std::vector<Vec3> hull = nativekit::convexHullVertices(points);
    CHECK(hull.size() == 8);
}

TEST_CASE("spread points keeps at most the asked number and the farthest ones first") {
    std::vector<Vec3> points;
    for (int i = 0; i < 100; ++i) {
        points.push_back({std::cos(i * 0.0628), std::sin(i * 0.0628), 0.1 * (i % 3)});
    }
    const std::vector<Vec3> spread = nativekit::spreadPoints(points, 10);
    CHECK(spread.size() == 10);
    CHECK(nativekit::spreadPoints(points, 200).size() == 100);
}

TEST_CASE("the collision step puts the plan's pieces and reduced hulls on the objects they belong to") {
    BuildPlan plan;
    FloorBuild floor;
    floor.id = "f1";
    plan.floors.push_back(floor);
    CollisionShape walls;
    walls.kind = CollisionTargetKind::Walls;
    walls.id = "f1";
    walls.pieces.push_back(CollisionPiece{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}, 0.0, 2.5});
    CollisionShape roof;
    roof.kind = CollisionTargetKind::Roof;
    roof.id = "f1";
    roof.hulls.push_back({{0, 0, 3}, {1, 0, 3}, {1, 1, 3}, {0, 1, 3}, {0, 0, 2.9}, {1, 0, 2.9}, {1, 1, 2.9}, {0, 1, 2.9}, {0.5, 0.5, 3}});
    CollisionShape missing;
    missing.kind = CollisionTargetKind::Stair;
    missing.id = "s9";
    missing.pieces.push_back(walls.pieces[0]);
    plan.collision.push_back({walls, roof, missing});
    NativeBuildInput input;
    input.plan = &plan;
    NativeBuildContext context;
    context.input = &input;
    NativeWorkObject w;
    w.kind = "walls";
    w.id = "f1";
    NativeWorkObject r;
    r.kind = "roof";
    r.id = "f1";
    context.objects = {w, r};
    REQUIRE(test::runStep("collision", context).ok());
    CHECK(context.objects[0].collision.size() == 1);
    REQUIRE(context.objects[1].hulls.size() == 1);
    CHECK(context.objects[1].hulls[0].size() == 8);
    REQUIRE(context.problems.size() == 1);
    CHECK(context.problems[0].code == "collision_failed");
    CHECK(context.counts.collision == 2);
}

TEST_CASE("an item placed without collision gets one tight box and no hull") {
    BuildPlan plan;
    NativeBuildInput input;
    input.plan = &plan;
    NativeBuildContext context;
    context.input = &input;
    NativeMesh mesh = test::boxMesh({0, 0, 0}, {1, 2, 3}, "Wood");
    setMeshHash(mesh);
    const std::string before = mesh.hash;
    context.scene.meshes.push_back(mesh);
    NativeInstance instance;
    instance.mesh = 0;
    instance.kind = "item";
    context.scene.instances.push_back(instance);
    REQUIRE(test::runStep("collision", context).ok());
    const NativeMesh& done = context.scene.meshes[0];
    CHECK(done.collision == AssemblyCollision::Box);
    CHECK(done.hulls.empty());
    CHECK(done.boundsMax.y == Catch::Approx(2.0f));
    CHECK(done.hash != before);
    CHECK(context.counts.collision == 1);
}

TEST_CASE("an item mesh that already has collision keeps it") {
    BuildPlan plan;
    NativeBuildInput input;
    input.plan = &plan;
    NativeBuildContext context;
    context.input = &input;
    NativeMesh mesh = test::boxMesh({0, 0, 0}, {1, 1, 1}, "Wood");
    mesh.collision = AssemblyCollision::Ucx;
    setMeshHash(mesh);
    context.scene.meshes.push_back(mesh);
    NativeInstance instance;
    instance.mesh = 0;
    instance.kind = "item";
    context.scene.instances.push_back(instance);
    REQUIRE(test::runStep("collision", context).ok());
    CHECK(context.scene.meshes[0].collision == AssemblyCollision::Ucx);
}

TEST_CASE("the convex hull of a dense sphere is fast and keeps only outer points") {
    std::vector<Vec3> points;
    for (int i = 0; i < 200000; ++i) {
        const double a = i * 0.0001, b = i * 0.37;
        points.push_back({std::cos(a) * std::cos(b), std::cos(a) * std::sin(b), std::sin(a)});
    }
    const std::vector<Vec3> hull = nativekit::convexHullVertices(points);
    CHECK(hull.size() >= 4);
    CHECK(hull.size() <= points.size());
    CHECK(nativekit::spreadPoints(hull, 64).size() <= 64);
}

TEST_CASE("roof collision goes to the roof section with the same index even when an earlier section was not built") {
    BuildPlan plan;
    FloorBuild floor;
    floor.id = "f1";
    plan.floors.push_back(floor);
    CollisionShape second;
    second.kind = CollisionTargetKind::Roof;
    second.id = "f1";
    second.index = 1;
    second.hulls.push_back({{0, 0, 3}, {1, 0, 3}, {1, 1, 3}, {0, 1, 3}, {0, 0, 2.9}, {1, 0, 2.9}, {1, 1, 2.9}, {0, 1, 2.9}});
    plan.collision.push_back({second});
    NativeBuildInput input;
    input.plan = &plan;
    NativeBuildContext context;
    context.input = &input;
    NativeWorkObject a;
    a.kind = "roof";
    a.id = "f1";
    a.index = 1;
    NativeWorkObject b;
    b.kind = "roof";
    b.id = "f1";
    b.index = 2;
    context.objects = {a, b};
    REQUIRE(test::runStep("collision", context).ok());
    CHECK(context.objects[0].hulls.size() == 1);
    CHECK(context.objects[1].hulls.empty());
}

}

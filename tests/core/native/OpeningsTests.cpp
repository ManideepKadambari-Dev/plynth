#include "StepTestSupport.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

namespace plynth {

using Catch::Approx;

TEST_CASE("the openings step cuts every cutter of a floor out of its walls in one go") {
    BuildPlan plan = test::openingPlan();
    NativeBuildInput input;
    input.plan = &plan;
    NativeBuildContext context;
    context.input = &input;
    NativeWorkObject walls;
    walls.object = "f1_Walls";
    walls.kind = "walls";
    walls.id = "f1";
    walls.floor = "f1";
    walls.mesh = test::boxMesh({0, -0.1, 0}, {4, 0.1, 3}, "Exterior_Wall");
    context.objects.push_back(walls);
    const double before = test::meshVolume(context.objects[0].mesh);

    REQUIRE(test::runStep("openings", context).ok());

    CHECK(context.problems.empty());
    CHECK(context.counts.openingsCut == 1);
    const NativeMesh& cut = context.objects[0].mesh;
    CHECK(before - test::meshVolume(cut) == Approx(1.0 * 2.1 * 0.2).margin(1e-4));
    CHECK(test::meshIsClosed(cut));
    bool reveal = false;
    for (const NativeSubmesh& s : cut.submeshes) {
        reveal = reveal || s.slot == "Reveal";
    }
    CHECK(reveal);
}

TEST_CASE("an opening with no walls to cut into is reported as cut_failed") {
    BuildPlan plan = test::openingPlan();
    NativeBuildInput input;
    input.plan = &plan;
    NativeBuildContext context;
    context.input = &input;
    REQUIRE(test::runStep("openings", context).ok());
    REQUIRE(context.problems.size() == 1);
    CHECK(context.problems[0].code == "cut_failed");
    CHECK(context.problems[0].object == "o1");
}

TEST_CASE("a cutter that misses the wall is cut_failed and the walls stay as they were") {
    BuildPlan plan = test::openingPlan();
    for (Vec3& p : plan.floors[0].openings[0].cutter.right) {
        p.x += 20.0;
    }
    for (Vec3& p : plan.floors[0].openings[0].cutter.left) {
        p.x += 20.0;
    }
    NativeBuildInput input;
    input.plan = &plan;
    NativeBuildContext context;
    context.input = &input;
    NativeWorkObject walls;
    walls.kind = "walls";
    walls.id = "f1";
    walls.mesh = test::boxMesh({0, -0.1, 0}, {4, 0.1, 3}, "Exterior_Wall");
    context.objects.push_back(walls);
    const double before = test::meshVolume(context.objects[0].mesh);
    REQUIRE(test::runStep("openings", context).ok());
    REQUIRE(context.problems.size() == 1);
    CHECK(context.problems[0].code == "cut_failed");
    CHECK(test::meshVolume(context.objects[0].mesh) == Approx(before));
}

TEST_CASE("a doorway that reaches the floor gets a threshold object") {
    BuildPlan plan = test::openingPlan();
    plan.floors[0].openings[0].threshold = {{1.5, -0.1}, {2.5, -0.1}, {2.5, 0.1}, {1.5, 0.1}};
    NativeBuildInput input;
    input.plan = &plan;
    NativeBuildContext context;
    context.input = &input;
    NativeWorkObject walls;
    walls.kind = "walls";
    walls.id = "f1";
    walls.mesh = test::boxMesh({0, -0.1, 0}, {4, 0.1, 3}, "Exterior_Wall");
    context.objects.push_back(walls);
    REQUIRE(test::runStep("openings", context).ok());
    const NativeWorkObject* thresholds = nullptr;
    for (const NativeWorkObject& o : context.objects) {
        if (o.kind == "thresholds") {
            thresholds = &o;
        }
    }
    REQUIRE(thresholds != nullptr);
    CHECK(thresholds->mesh.indices.size() == 6);
    CHECK(thresholds->mesh.submeshes[0].slot == "Threshold");
}

TEST_CASE("the fills step makes a door with a frame, a leaf and a handle inside the opening") {
    BuildPlan plan = test::openingPlan();
    NativeBuildInput input;
    input.plan = &plan;
    NativeBuildContext context;
    context.input = &input;
    REQUIRE(test::runStep("fills", context).ok());
    REQUIRE(context.objects.size() == 2);
    const NativeWorkObject& door = context.objects[0];
    CHECK(door.object == "f1_o1_Door");
    CHECK(door.kind == "door");
    CHECK(door.id == "o1");
    CHECK_FALSE(door.hinge.has_value());
    CHECK(context.counts.fills == 1);
    std::set<std::string> slots;
    for (const NativeSubmesh& s : door.mesh.submeshes) {
        slots.insert(s.slot);
    }
    CHECK(slots == std::set<std::string>{"Frame"});
    const NativeWorkObject& leaf = context.objects[1];
    CHECK(leaf.object == "f1_o1_Leaf");
    CHECK(leaf.kind == "door");
    CHECK(leaf.id == "o1");
    REQUIRE(leaf.hinge.has_value());
    CHECK(leaf.hinge->x == Catch::Approx(1.55));
    CHECK(std::abs(leaf.openAngle) == Catch::Approx(90.0));
    std::set<std::string> leafSlots;
    for (const NativeSubmesh& s : leaf.mesh.submeshes) {
        leafSlots.insert(s.slot);
    }
    CHECK(leafSlots == std::set<std::string>{"Door", "Handle"});
    CHECK(door.mesh.boundsMin.x >= 1.5f - 1e-4f);
    CHECK(door.mesh.boundsMax.x <= 2.5f + 1e-4f);
    CHECK(door.mesh.boundsMin.z >= -1e-4f);
    CHECK(door.mesh.boundsMax.z <= 2.1f + 1e-4f);
}

TEST_CASE("a window opening gets a frame and glass, and a jali fill gets holes") {
    BuildPlan plan = test::openingPlan();
    OpeningBuild& o = plan.floors[0].openings[0];
    o.type = OpeningType::Window;
    o.sill = 0.9;
    o.outline = {{-0.6, 0.0}, {0.6, 0.0}, {0.6, 1.2}, {-0.6, 1.2}};
    o.innerOutline = {{-0.55, 0.05}, {0.55, 0.05}, {0.55, 1.15}, {-0.55, 1.15}};
    NativeBuildInput input;
    input.plan = &plan;
    {
        NativeBuildContext context;
        context.input = &input;
        REQUIRE(test::runStep("fills", context).ok());
        REQUIRE(context.objects.size() == 2);
        CHECK(context.objects[0].object == "f1_o1_Window");
        CHECK(context.objects[1].object == "f1_o1_Sash");
        REQUIRE(context.objects[1].hinge.has_value());
        CHECK(std::abs(context.objects[1].openAngle) == Catch::Approx(70.0));
        std::set<std::string> slots;
        for (const NativeSubmesh& s : context.objects[0].mesh.submeshes) {
            slots.insert(s.slot);
        }
        CHECK(slots == std::set<std::string>{"Frame"});
        CHECK(context.objects[1].mesh.submeshes[0].slot == "Glass");
    }
    o.fill = "jali";
    NativeBuildContext jali;
    jali.input = &input;
    REQUIRE(test::runStep("fills", jali).ok());
    REQUIRE(jali.objects.size() == 1);
    CHECK(jali.objects[0].mesh.indices.size() > 300);
}

TEST_CASE("fills are left out when the settings say so, and a ruined opening has none") {
    BuildPlan plan = test::openingPlan();
    NativeBuildInput input;
    input.plan = &plan;
    input.settings.fillOpenings = false;
    NativeBuildContext context;
    context.input = &input;
    REQUIRE(test::runStep("fills", context).ok());
    CHECK(context.objects.empty());
    input.settings.fillOpenings = true;
    plan.floors[0].openings[0].ruined = true;
    REQUIRE(test::runStep("fills", context).ok());
    CHECK(context.objects.empty());
}

TEST_CASE("the triangulation of a polygon with a hole covers exactly the area between them") {
    const std::vector<std::vector<Vec2>> rings = {{{0, 0}, {2, 0}, {2, 2}, {0, 2}}, {{0.5, 0.5}, {0.5, 1.5}, {1.5, 1.5}, {1.5, 0.5}}};
    const auto tris = nativekit::triangulate(rings);
    std::vector<Vec2> all;
    for (const auto& r : rings) {
        all.insert(all.end(), r.begin(), r.end());
    }
    double area = 0.0;
    for (const auto& t : tris) {
        area += nativekit::ringArea({all[t[0]], all[t[1]], all[t[2]]});
    }
    CHECK(area == Approx(3.0));
}

}

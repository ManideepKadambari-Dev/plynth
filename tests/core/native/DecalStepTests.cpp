#include "StepTestSupport.h"

#include "../TestSupport.h"

#include <plynth/core/Project.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <fstream>

using namespace plynth;
using Catch::Approx;

namespace {

// A plan with one decal of 0.5 by 1.2 m on a wall that faces minus Y, its bottom left corner at x 1, z 0.8. The picture is
// a material with a tile of 0.25 m.
struct Laid {
    explicit Laid(const std::filesystem::path& opacity)
    {
        PartFace face;
        face.outline = {{1.0, -0.1, 0.8}, {1.5, -0.1, 0.8}, {1.5, -0.1, 2.0}, {1.0, -0.1, 2.0}};
        face.slot = "Decal_decal_wall_crack";
        BuildPart part;
        part.object = "f1_d1_Decal";
        part.kind = "decal";
        part.id = "d1";
        part.bevel = false;
        part.faces.push_back(face);
        FloorBuild floor;
        floor.id = "f1";
        plan.floors.push_back(floor);
        plan.floorParts.push_back({part});
        BuildMaterial material;
        material.id = "decal_wall_crack";
        material.tileSize = {0.25, 0.25};
        material.opacity = opacity;
        plan.materials.push_back(material);
        plan.materialSlots.push_back({face.slot, "decal_wall_crack", "Wall_Outside"});
        project = makeNewProject();
        Decal decal;
        decal.id = "d1";
        decal.decal = "decal_wall_crack";
        project.plan.floors.front().decals.push_back(decal);
        input.plan = &plan;
        input.project = &project;
        context.input = &input;
    }

    // Runs the steps a decal goes through.
    void build()
    {
        for (const char* step : {"parts", "uvs", "decals"}) test::requireOk(test::runStep(step, context));
    }

    BuildPlan plan;
    Project project;
    NativeBuildInput input;
    NativeBuildContext context;
};

}

TEST_CASE("a decal shows its whole picture once, whatever its size and the material's tile", "[core][native][decal]")
{
    test::TempDir dir("decal-uv");
    const std::filesystem::path opacity = dir.path() / "opacity.png";
    std::ofstream(opacity, std::ios::binary) << "picture";
    Laid laid(opacity);
    laid.build();
    CHECK(laid.context.problems.empty());
    REQUIRE(laid.context.objects.size() == 1);
    const NativeMesh& mesh = laid.context.objects[0].mesh;
    REQUIRE(mesh.uvs.size() == 1);
    REQUIRE(mesh.uvs[0].size() == mesh.positions.size());
    REQUIRE(mesh.indices.size() == 6);
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        CHECK(mesh.uvs[0][i].x == Approx((mesh.positions[i].x - 1.0) / 0.5).margin(1e-5));
        CHECK(mesh.uvs[0][i].y == Approx((2.0 - mesh.positions[i].z) / 1.2).margin(1e-5));
    }
}

TEST_CASE("a decal with no picture in the library is left out with a warning", "[core][native][decal]")
{
    // No opacity map at all, one whose file is gone, and a slot with no library material.
    for (int kind = 0; kind < 3; ++kind) {
        CAPTURE(kind);
        Laid laid(kind == 1 ? std::filesystem::path("not-there/opacity.png") : std::filesystem::path());
        if (kind == 2) laid.plan.materialSlots[0].material.clear();
        laid.build();
        CHECK(laid.context.objects.empty());
        REQUIRE(laid.context.problems.size() == 1);
        const BuildProblem& problem = laid.context.problems[0];
        CHECK(problem.code == "decal_picture_missing");
        CHECK(problem.severity == BuildSeverity::Warning);
        CHECK(problem.object == "d1");
        CHECK(problem.message ==
              "The decal d1 has no picture in the library (the material decal_wall_crack with an opacity map), so it is left out.");
    }
}

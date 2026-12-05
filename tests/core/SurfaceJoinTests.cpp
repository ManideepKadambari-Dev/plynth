#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildGeometry.h>
#include <plynth/core/BuildJob.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <cmath>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// The square floor with room r<n> on its four walls, its points and walls numbered from first.
Floor squareStorey(const std::string& id, int first)
{
    Floor f = test::squareFloorWithWalls();
    f.id = id;
    f.name = id;
    for (std::size_t i = 0; i < f.points.size(); ++i) f.points[i].id = "p" + std::to_string(first + static_cast<int>(i));
    for (std::size_t i = 0; i < f.walls.size(); ++i) {
        Wall& w = f.walls[i];
        w.id = "w" + std::to_string(first + static_cast<int>(i));
        w.from = "p" + std::to_string(first + static_cast<int>(i));
        w.to = "p" + std::to_string(first + static_cast<int>((i + 1) % 4));
    }
    Room r;
    r.id = "r" + std::to_string(first);
    for (const Wall& w : f.walls) r.walls.push_back(w.id);
    f.rooms.push_back(r);
    return f;
}

// A house of two storeys of the same square, one over the other.
Project twoStoreySquare()
{
    Project p = makeNewProject();
    p.plan.floors[0] = squareStorey("f1", 1);
    p.plan.floors.push_back(squareStorey("f2", 5));
    return p;
}

// The build job's params of a project.
Json jobParams(const Project& project)
{
    test::TempDir tmp("surface-join");
    const BuildPlan plan = makeBuildPlan(project, {});
    const Json job = makeBuildJob(project, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");
    INFO(test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump())));
    REQUIRE(test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump())).empty());
    return job["params"];
}

}

TEST_CASE("the slab between two storeys takes the outside wall's slot and is flush with both walls", "[core][build][uvjoin]") {
    const Json params = jobParams(twoStoreySquare());
    const Json& slab = params["floors"][0]["slab"];
    REQUIRE(slab["polygons"].size() == 1);
    REQUIRE(slab["side_faces"].size() == 1);
    const Json& outline = slab["side_faces"][0]["outline"];
    REQUIRE(outline.size() == slab["polygons"][0]["outline"].size());
    const std::string wallSlot = params["floors"][0]["wall_solids"][0]["outline"]["edges"][0]["slot"];
    for (const Json& face : outline) {
        REQUIRE(face["flush_bottom"] == true);
        REQUIRE(face["flush_top"] == true);
        REQUIRE(face["slot"] == wallSlot);
    }
}

TEST_CASE("the slab of the top storey is flush with the walls below only", "[core][build][uvjoin]") {
    const Json params = jobParams(twoStoreySquare());
    const Json& slab = params["floors"][1]["slab"];
    if (slab["polygons"].empty()) return;
    for (const Json& face : slab["side_faces"][0]["outline"]) {
        REQUIRE(face["flush_bottom"] == true);
        REQUIRE(face["flush_top"] == false);
    }
}

TEST_CASE("an upper storey set back from the walls below meets no slab edge face from above", "[core][build][uvjoin]") {
    Project p = twoStoreySquare();
    for (Wall& w : p.plan.floors[1].walls) w.thickness = 0.1;
    const Json params = jobParams(p);
    const Json& slab = params["floors"][0]["slab"];
    REQUIRE(slab["side_faces"].size() == slab["polygons"].size());
    for (const Json& face : slab["side_faces"][0]["outline"]) {
        REQUIRE(face["flush_bottom"] == true);
        REQUIRE(face["flush_top"] == false);
    }
}

#include "UprightHull.h"
#include "BuildFixtures.h"
#include "CatalogSupport.h"
#include "FakeBlender.h"
#include "MaterialFixtures.h"
#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/Build.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/Collision.h>
#include <plynth/core/Roofs.h>
#include <plynth/core/Materials.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/ProjectJson.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using Catch::Approx;
namespace fs = std::filesystem;

namespace {

// The path of a build test data file.
fs::path dataFile(const std::string& name)
{
    return fs::path(PLYNTH_TEST_DATA_DIR) / "buildjob" / name;
}

// A data file as ordered JSON.
Json readData(const std::string& name)
{
    return Json::parse(plynth::test::readTextFile(dataFile(name)));
}

// The codes of a list of problems.
std::vector<std::string> codes(const std::vector<BuildProblem>& problems)
{
    std::vector<std::string> out;
    for (const BuildProblem& p : problems) out.push_back(p.code);
    return out;
}

// Checks a job against the job schema.
std::string jobProblem(const Json& job)
{
    return plynth::test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
}

}

TEST_CASE("makeBuildPlan leaves out what cannot be built and says why", "[core][build]") {
    const Project project = buildProject();
    const BuildPlan plan = makeBuildPlan(project, sampleAssetSource());

    REQUIRE(plan.floors.size() == 1);
    const FloorBuild& floor = plan.floors[0];
    REQUIRE(floor.id == "f1");
    REQUIRE(floor.wallSolids.size() == 1);
    REQUIRE(floor.openings.size() == 1);
    REQUIRE(floor.openings[0].id == "o1");
    REQUIRE(floor.rooms.size() == 1);
    REQUIRE(floor.rooms[0].id == "r1");
    REQUIRE(floor.items.size() == 2);
    REQUIRE(floor.items[0].id == "i1");
    REQUIRE(floor.items[1].id == "i4");

    REQUIRE(plan.assets.size() == 1);
    REQUIRE(plan.assets[0].id == "sofa");
    REQUIRE(plan.assets[0].blendFile == fs::path("D:/Library/assets/items/sofa/asset.blend"));

    REQUIRE(codes(plan.problems) == std::vector<std::string>{"opening_does_not_fit", "room_not_closed", "overlaps_item",
                                                              "missing_asset", "asset_broken", "overlaps_item"});
    const std::vector<std::string> objects{"o2", "r2", "i1", "i2", "i3", "i4"};
    for (std::size_t i = 0; i < plan.problems.size(); ++i) {
        REQUIRE(plan.problems[i].object == objects[i]);
        REQUIRE(plan.problems[i].floor == "f1");
        REQUIRE(plan.problems[i].step == kCheckStep);
        REQUIRE_FALSE(plan.problems[i].message.empty());
    }
    REQUIRE(plan.problems[0].severity == BuildSeverity::Error);
    REQUIRE(plan.problems[1].severity == BuildSeverity::Error);
    REQUIRE(plan.problems[2].severity == BuildSeverity::Warning);
    REQUIRE(plan.problems[3].severity == BuildSeverity::Error);
    REQUIRE(plan.problems[4].severity == BuildSeverity::Error);
    REQUIRE(plan.problems[5].severity == BuildSeverity::Warning);
}

TEST_CASE("makeBuildPlan stacks floors by elevation", "[core][build]") {
    Project project = buildProject();
    Floor upstairs = project.plan.floors[0];
    upstairs.id = "f2";
    upstairs.openings.clear();
    upstairs.rooms.resize(1);
    upstairs.items.clear();
    project.plan.floors.push_back(upstairs);
    const BuildPlan plan = makeBuildPlan(project, sampleAssetSource());
    REQUIRE(plan.floors.size() == 2);
    REQUIRE(plan.floors[0].elevation == 0.0);
    REQUIRE(plan.floors[1].id == "f2");
    REQUIRE(plan.floors[1].elevation == 3.2);
    REQUIRE(plan.floors[1].rooms[0].floorZ == 3.2);
}

TEST_CASE("an empty asset source means no library", "[core][build]") {
    const BuildPlan plan = makeBuildPlan(buildProject(), {});
    REQUIRE(plan.assets.empty());
    REQUIRE(plan.floors[0].items.empty());
    REQUIRE_FALSE(plan.problems.empty());
    REQUIRE(plan.problems[0].code == "no_library");
    REQUIRE(plan.problems[0].severity == BuildSeverity::Error);
    REQUIRE(plan.problems[0].object.empty());
    REQUIRE(plan.problems[0].floor.empty());
    REQUIRE(codes(plan.problems) == std::vector<std::string>{"no_library", "opening_does_not_fit", "room_not_closed"});
}

TEST_CASE("checkBuildable needs a wall somewhere", "[core][build]") {
    const Status empty = checkBuildable(makeEmptyPlan());
    REQUIRE(empty.code == ErrorCode::InvalidValue);
    REQUIRE(empty.message == "The plan has no walls to build.");
    plynth::test::requireOk(checkBuildable(buildProject().plan));
}

TEST_CASE("severity names", "[core][build]") {
    REQUIRE(buildSeverityName(BuildSeverity::Error) == "error");
    REQUIRE(buildSeverityName(BuildSeverity::Warning) == "warning");
    REQUIRE(buildSeverityFromName("warning") == BuildSeverity::Warning);
    REQUIRE_FALSE(buildSeverityFromName("fatal"));
}

TEST_CASE("buildProblemToJson uses null for an empty floor or object", "[core][build]") {
    BuildProblem p;
    p.code = "no_library";
    p.severity = BuildSeverity::Error;
    p.message = "No library.";
    p.step = "check";
    const Json json = buildProblemToJson(p);
    REQUIRE(json["floor"].is_null());
    REQUIRE(json["object"].is_null());
    REQUIRE(json["severity"] == "error");
    p.floor = "f1";
    p.object = "i2";
    const Json full = buildProblemToJson(p);
    REQUIRE(full["floor"] == "f1");
    REQUIRE(full["object"] == "i2");
}








namespace {

// The plan with a door and a window of the materials tests: the split room, a window on w3, tile in r2, and
// the broken material plaster on the outside of w5.
Project materialsProject()
{
    Project project = splitRoomProject();
    Floor& f = project.plan.floors[0];
    Opening window;
    window.id = "o2";
    window.wall = "w3";
    window.offset = 2.0;
    window.type = OpeningType::Window;
    window.width = 1.2;
    window.height = 1.2;
    window.sill = 0.9;
    f.openings.push_back(window);
    findRoom(f, "r2")->floorMaterial = "tile";
    findRoom(f, "r2")->wallMaterial = "tile";
    findWall(f, "w5")->materialOutside = "plaster";
    return project;
}

// The id of a material when the sample source can use it, otherwise null.
Json usableOrNull(const std::optional<std::string>& id)
{
    if (!id) return nullptr;
    const std::optional<BuildMaterialState> state = sampleMaterialSource()(*id);
    return state && !state->broken ? Json(*id) : Json(nullptr);
}

// Every ring of every wall solid of the first floor of a job.
std::vector<Json> rings(const Json& job)
{
    std::vector<Json> out;
    for (const Json& solid : job["params"]["floors"][0]["wall_solids"]) {
        out.push_back(solid["outline"]);
        for (const Json& hole : solid["holes"]) out.push_back(hole);
    }
    return out;
}

}









namespace {

// The area of a world polygon with holes.
double worldArea(const WorldPolygon& p)
{
    double a = signedArea(p.outline);
    for (const std::vector<Vec2>& h : p.holes) a += signedArea(h);
    return a;
}

double worldArea(const std::vector<WorldPolygon>& list)
{
    double a = 0.0;
    for (const WorldPolygon& p : list) a += worldArea(p);
    return a;
}

// Two floors of the square room r1, ceilings 3.0 and slabs 0.2, a U shaped stair on f1 inside the room.
Project stairProject()
{
    Project project = buildProject();
    Floor& f1 = project.plan.floors[0];
    f1.openings.clear();
    f1.items.clear();
    f1.rooms.resize(1);
    Floor upstairs = f1;
    upstairs.id = "f2";
    upstairs.name = "Floor 2";
    for (Point& p : upstairs.points) p.id += "u";
    for (Wall& w : upstairs.walls) {
        w.id += "u";
        w.from += "u";
        w.to += "u";
    }
    for (Room& r : upstairs.rooms) {
        r.id += "u";
        for (Id& w : r.walls) w += "u";
    }
    project.plan.floors.push_back(upstairs);
    Stair stair;
    stair.id = "s1";
    stair.type = "u_shape";
    stair.x = 2.0;
    stair.y = 0.5;
    project.plan.floors[0].stairs.push_back(stair);
    return project;
}

}

TEST_CASE("the build plan has a stair, its holes and the slab on a two floor plan", "[core][build][stairs]") {
    const Project project = stairProject();
    const BuildPlan plan = makeBuildPlan(project, {});
    REQUIRE(plan.floors.size() == 2);
    const FloorBuild& f1 = plan.floors[0];
    const FloorBuild& f2 = plan.floors[1];
    REQUIRE(f2.elevation == 3.2);

    REQUIRE(f1.stairs.size() == 1);
    REQUIRE(f1.stairs[0].riserCount == 17);
    REQUIRE(f1.stairs[0].type == "u_shape");
    REQUIRE(f1.stairs[0].toFloor == "f2");
    REQUIRE(f1.stairs[0].steps.front().bottom == 0.0);
    REQUIRE(f2.stairs.empty());
    for (const StairStepBuild& step : f1.stairs[0].steps) REQUIRE(signedArea(step.outline) > 0.0);
    const double holeArea = worldArea(f1.stairs[0].hole);
    REQUIRE(holeArea > 2.0);

    const double whole = worldArea(plan.floors[0].rooms[0].polygons);
    REQUIRE(worldArea(f1.rooms[0].ceilingPolygons) == Approx(whole - holeArea).margin(1e-6));
    REQUIRE(worldArea(f1.rooms[0].polygons) == Approx(whole).margin(1e-6));
    REQUIRE(worldArea(f2.rooms[0].polygons) == Approx(whole - holeArea).margin(1e-6));
    REQUIRE(worldArea(f2.rooms[0].ceilingPolygons) == Approx(whole).margin(1e-6));

    REQUIRE(f1.slab.bottom == 3.0);
    REQUIRE(f1.slab.top == Approx(3.2));
    REQUIRE(f1.slab.polygons.size() == 1);
    REQUIRE(f1.slab.polygons[0].holes.size() == 1);
    REQUIRE(f1.slab.undersides.empty());

    REQUIRE(f1.roofs.empty());
    REQUIRE(f2.roofs.size() == 1);
    REQUIRE(plan.problems.empty());
}

TEST_CASE("a stair on the top floor is an error and is not built", "[core][build][stairs]") {
    Project project = stairProject();
    Stair stair;
    stair.id = "s2";
    stair.x = 2.0;
    stair.y = 0.5;
    project.plan.floors[1].stairs.push_back(stair);
    const BuildPlan plan = makeBuildPlan(project, {});
    REQUIRE(plan.floors[1].stairs.empty());
    REQUIRE(plan.floors[0].stairs.size() == 1);
    bool found = false;
    for (const BuildProblem& p : plan.problems) {
        if (p.code != "stair_no_floor_above") continue;
        found = true;
        REQUIRE(p.severity == BuildSeverity::Error);
        REQUIRE(p.floor == "f2");
        REQUIRE(p.object == "s2");
    }
    REQUIRE(found);
}

TEST_CASE("the roofs follow what lies above each floor", "[core][build][roofs]") {
    Project project = stairProject();
    project.plan.floors[0].stairs.clear();
    REQUIRE(makeBuildPlan(project, {}).floors[0].roofs.empty());

    for (Point& p : project.plan.floors[1].points) p.x -= 2.0;
    const BuildPlan half = makeBuildPlan(project, {});
    REQUIRE(half.floors[0].roofs.size() == 1);
    REQUIRE(half.floors[1].roofs.size() == 1);
}



namespace {

// Requires one entry of sides per slab polygon and one name per ring edge, and returns how many are "well".
std::size_t checkSlabSides(const Json& slab)
{
    REQUIRE(slab.contains("sides"));
    REQUIRE(slab.contains("tops"));
    const Json& polygons = slab["polygons"];
    const Json& sides = slab["sides"];
    REQUIRE(sides.size() == polygons.size());
    std::size_t wells = 0;
    for (std::size_t i = 0; i < polygons.size(); ++i) {
        REQUIRE(sides[i]["outline"].size() == polygons[i]["outline"].size());
        REQUIRE(sides[i]["holes"].size() == polygons[i]["holes"].size());
        for (const Json& name : sides[i]["outline"]) wells += name == "well" ? 1 : 0;
        for (std::size_t h = 0; h < polygons[i]["holes"].size(); ++h) {
            REQUIRE(sides[i]["holes"][h].size() == polygons[i]["holes"][h].size());
            for (const Json& name : sides[i]["holes"][h]) wells += name == "well" ? 1 : 0;
        }
    }
    return wells;
}

}



namespace {

// The materials plan with r1 a living room and r2 a bedroom.
Project typedRoomsProject()
{
    Project project = materialsProject();
    Floor& f = project.plan.floors[0];
    findRoom(f, "r1")->type = "living";
    findRoom(f, "r2")->type = "bedroom";
    return project;
}

// The slot table of a job by name.
std::map<std::string, Json> slotTable(const Json& job)
{
    std::map<std::string, Json> out;
    for (const Json& slot : job["params"]["slots"]) out.emplace(slot["name"].get<std::string>(), slot);
    return out;
}


}












namespace {

// The shape of a kind in a floor's collision, or null.
const CollisionShape* shapeOf(const std::vector<CollisionShape>& shapes, CollisionTargetKind kind, const Id& id = {})
{
    for (const CollisionShape& s : shapes) {
        if (s.kind == kind && (id.empty() || s.id == id)) return &s;
    }
    return nullptr;
}

// The area of the pieces of a shape.
double pieceArea(const CollisionShape& shape)
{
    double sum = 0.0;
    for (const CollisionPiece& p : shape.pieces) sum += signedArea(p.outline);
    return sum;
}

// A material source that has every id.
BuildMaterialSource anyMaterial()
{
    return [](std::string_view id) -> std::optional<BuildMaterialState> {
        BuildMaterialState state;
        state.material.id = std::string(id);
        state.material.baseColor = "D:/Library/" + std::string(id) + ".png";
        return state;
    };
}

}

TEST_CASE("the slab and stair collision of a two floor plan", "[core][build][collision][stairs]") {
    const Project project = stairProject();
    const BuildPlan plan = makeBuildPlan(project, {});
    const FloorBuild& f1 = plan.floors[0];
    const std::vector<CollisionShape>& shapes = plan.collision[0];

    const CollisionShape* slab = shapeOf(shapes, CollisionTargetKind::Slab, "f1");
    REQUIRE(slab);
    REQUIRE(pieceArea(*slab) == Approx(worldArea(f1.slab.polygons)).margin(1e-6));
    for (const CollisionPiece& p : slab->pieces) {
        REQUIRE(isConvexRing(p.outline));
        REQUIRE(p.bottom == Approx(f1.slab.bottom));
        REQUIRE(p.top == Approx(f1.slab.top));
    }

    const CollisionShape* stair = shapeOf(shapes, CollisionTargetKind::Stair, "s1");
    REQUIRE(stair);
    REQUIRE(stair->pieces.size() == f1.stairs[0].steps.size());
    for (std::size_t i = 0; i < stair->pieces.size(); ++i) {
        REQUIRE(stair->pieces[i].bottom == Approx(f1.stairs[0].steps[i].bottom));
        REQUIRE(stair->pieces[i].top == Approx(f1.stairs[0].steps[i].top));
        REQUIRE(isConvexRing(stair->pieces[i].outline));
    }
    REQUIRE(stair->hulls.empty());
}

TEST_CASE("the ceiling collision leaves the stair hole open", "[core][build][collision][stairs]") {
    const Project project = stairProject();
    const BuildPlan plan = makeBuildPlan(project, {});
    const FloorBuild& f1 = plan.floors[0];
    const CollisionShape* ceiling = shapeOf(plan.collision[0], CollisionTargetKind::Ceiling, f1.rooms[0].id);
    REQUIRE(ceiling);
    REQUIRE(pieceArea(*ceiling) == Approx(worldArea(f1.rooms[0].ceilingPolygons)).margin(1e-6));
    REQUIRE(pieceArea(*ceiling) < worldArea(f1.rooms[0].polygons) - 2.0);
    const CollisionShape* floorShape = shapeOf(plan.collision[0], CollisionTargetKind::Floor, f1.rooms[0].id);
    REQUIRE(floorShape);
    REQUIRE(pieceArea(*floorShape) == Approx(worldArea(f1.rooms[0].polygons)).margin(1e-6));
}


TEST_CASE("the hulls of a gable roof lie on the covering planes", "[core][build][collision][roofs]") {
    Project project = stairProject();
    project.plan.roof.type = "gable";
    const BuildPlan plan = makeBuildPlan(project, {});
    const FloorBuild& f2 = plan.floors[1];
    REQUIRE(f2.roofs.size() == 1);
    const CollisionShape* roof = shapeOf(plan.collision[1], CollisionTargetKind::Roof, "f2");
    REQUIRE(roof);
    REQUIRE(roof->pieces.empty());
    REQUIRE(roof->hulls.size() >= 2);
    for (const std::vector<Vec3>& hull : roof->hulls) {
        if (isUprightHull(hull)) continue;
        const std::size_t half = hull.size() / 2;
        bool onSome = false;
        for (const RoofFace& face : f2.roofs[0].faces) {
            if (face.part != RoofPart::Covering || face.outline.size() < 3) continue;
            const Vec3& a = face.outline[0];
            const Vec3& b = face.outline[1];
            const Vec3& c = face.outline[2];
            const Vec3 u{b.x - a.x, b.y - a.y, b.z - a.z};
            const Vec3 v{c.x - a.x, c.y - a.y, c.z - a.z};
            const Vec3 n{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
            const double length = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
            if (length < 1e-9) continue;
            bool all = true;
            for (std::size_t i = 0; i < half; ++i) {
                const double d = ((hull[i].x - a.x) * n.x + (hull[i].y - a.y) * n.y + (hull[i].z - a.z) * n.z) / length;
                if (std::fabs(d) > 1e-6) all = false;
            }
            if (all) onSome = true;
        }
        REQUIRE(onSome);
    }
}



TEST_CASE("two stairs with different materials get the material in the slot name", "[core][build][slots][stairs]") {
    Project project = stairProject();
    Stair second = project.plan.floors[0].stairs[0];
    second.id = "s2";
    second.type = "straight";
    second.x = 0.6;
    second.y = 0.4;
    second.material = "concrete";
    project.plan.floors[0].stairs[0].material = "oak_planks";
    project.plan.floors[0].stairs.push_back(second);
    const BuildPlan plan = makeBuildPlan(project, {}, anyMaterial());
    REQUIRE(plan.floors[0].stairs.size() == 2);
    REQUIRE(plan.floorMaterials[0].stairs[0].slot == "Stair_OakPlanks");
    REQUIRE(plan.floorMaterials[0].stairs[1].slot == "Stair_Concrete");
    std::set<std::string> names;
    for (const BuildSlot& slot : plan.materialSlots) names.insert(slot.name);
    REQUIRE(names.count("Stair") == 0);
    REQUIRE(names.count("Stair_OakPlanks") == 1);
}


namespace {

// A floor's collision shapes of one kind.
std::vector<const CollisionShape*> shapesOfKind(const std::vector<CollisionShape>& shapes, CollisionTargetKind kind)
{
    std::vector<const CollisionShape*> out;
    for (const CollisionShape& s : shapes) {
        if (s.kind == kind) out.push_back(&s);
    }
    return out;
}

// The stair plan with a third floor above the second and the given slab thickness under each floor.
Project slabbedProject(double first, double second)
{
    Project project = stairProject();
    Floor third = project.plan.floors[1];
    third.id = "f3";
    third.name = "Floor 3";
    for (Point& p : third.points) p.id += "v";
    for (Wall& w : third.walls) {
        w.id += "v";
        w.from += "v";
        w.to += "v";
    }
    for (Room& r : third.rooms) {
        r.id += "v";
        for (Id& w : r.walls) w += "v";
    }
    project.plan.floors.push_back(third);
    project.plan.floors[0].slabThickness = first;
    project.plan.floors[1].slabThickness = second;
    // A door with sill 0 on the first wall of each floor, so every floor has threshold pieces.
    const char* suffix[] = {"", "u", "uv"};
    for (std::size_t i = 0; i < project.plan.floors.size(); ++i) {
        Opening door = doorOn(std::string("w1") + suffix[i], 2.0);
        door.id = std::string("o1") + suffix[i];
        project.plan.floors[i].openings = {door};
    }
    return project;
}

}

TEST_CASE("no collision under a floor rises above the next level, whatever the slab", "[core][build][collision][stairs]") {
    for (const double slab : {0.05, 0.1, 0.2}) {
        DYNAMIC_SECTION("slab " << slab) {
            const Project project = slabbedProject(slab, slab);
            const BuildPlan plan = makeBuildPlan(project, {});
            REQUIRE(plan.floors.size() == 3);
            for (std::size_t i = 0; i + 1 < plan.floors.size(); ++i) {
                const double nextLevel = plan.floors[i + 1].elevation;
                const double ceilingZ = plan.floors[i].elevation + plan.floors[i].ceilingHeight;
                for (const CollisionShape& shape : plan.collision[i]) {
                    // A stair's railing reaches up through the hole to the floor above, so it is left out like the stair.
                    if (shape.kind == CollisionTargetKind::Walls || shape.kind == CollisionTargetKind::Stair ||
                        shape.kind == CollisionTargetKind::Roof || shape.kind == CollisionTargetKind::Railing ||
                        shape.kind == CollisionTargetKind::Guard) {
                        continue;
                    }
                    for (const CollisionPiece& piece : shape.pieces) REQUIRE(piece.top <= nextLevel + 1e-9);
                }
                for (const CollisionShape* ceiling : shapesOfKind(plan.collision[i], CollisionTargetKind::Ceiling)) {
                    for (const CollisionPiece& piece : ceiling->pieces) {
                        REQUIRE(piece.top == Approx(ceilingZ + std::min(kCollisionSlabThickness, slab)).margin(1e-9));
                    }
                }
                for (const CollisionShape* shape : shapesOfKind(plan.collision[i + 1], CollisionTargetKind::Floor)) {
                    for (const CollisionPiece& piece : shape->pieces) REQUIRE(piece.bottom >= ceilingZ - 1e-9);
                }
                const auto thresholds = shapesOfKind(plan.collision[i + 1], CollisionTargetKind::Thresholds);
                REQUIRE_FALSE(thresholds.empty());
                for (const CollisionShape* shape : thresholds) {
                    REQUIRE_FALSE(shape->pieces.empty());
                    for (const CollisionPiece& piece : shape->pieces) REQUIRE(piece.bottom >= ceilingZ - 1e-9);
                }
            }
        }
    }
}

TEST_CASE("each floor's pieces go down by the slab of the floor below, the lowest by 0.1", "[core][build][collision][stairs]") {
    const Project project = slabbedProject(0.05, 0.2);
    const BuildPlan plan = makeBuildPlan(project, {});
    REQUIRE_FALSE(plan.floors[0].slabBelow.has_value());
    REQUIRE(plan.floors[1].slabBelow == 0.05);
    REQUIRE(plan.floors[2].slabBelow == 0.2);
    const std::vector<double> depth = {kCollisionSlabThickness, 0.05, kCollisionSlabThickness};
    for (std::size_t i = 0; i < plan.floors.size(); ++i) {
        const auto floors = shapesOfKind(plan.collision[i], CollisionTargetKind::Floor);
        REQUIRE_FALSE(floors.empty());
        for (const CollisionShape* shape : floors) {
            for (const CollisionPiece& piece : shape->pieces) {
                REQUIRE(piece.top - piece.bottom == Approx(depth[i]).margin(1e-9));
            }
        }
        const auto thresholds = shapesOfKind(plan.collision[i], CollisionTargetKind::Thresholds);
        REQUIRE_FALSE(thresholds.empty());
        for (const CollisionShape* shape : thresholds) {
            REQUIRE_FALSE(shape->pieces.empty());
            for (const CollisionPiece& piece : shape->pieces) {
                REQUIRE(piece.top - piece.bottom == Approx(depth[i]).margin(1e-9));
            }
        }
        const auto ceilings = shapesOfKind(plan.collision[i], CollisionTargetKind::Ceiling);
        const double up = i == 0 ? 0.05 : (i == 1 ? kCollisionSlabThickness : kCollisionSlabThickness);
        for (const CollisionShape* shape : ceilings) {
            for (const CollisionPiece& piece : shape->pieces) {
                REQUIRE(piece.top - piece.bottom == Approx(up).margin(1e-9));
            }
        }
    }
}

TEST_CASE("makeBuildPlan lists each usable material once and reports the others", "[core][build][materials]") {
    const Project project = materialsProject();
    const BuildPlan plan = makeBuildPlan(project, {}, sampleMaterialSource());

    std::vector<std::string> ids;
    for (const BuildMaterial& m : plan.materials) ids.push_back(m.id);
    REQUIRE(ids == std::vector<std::string>{"brushed_steel", "clear_glass", "concrete", "oak_planks", "painted_wood", "tile", "white_paint"});
    REQUIRE(plan.materials[1].tileSize == TileSize{2.0, 1.0});
    REQUIRE(plan.materials[1].baseColor == fs::path("D:/Library/materials/items/clear_glass/textures/base_color.png"));
    REQUIRE_FALSE(plan.materials[1].opacity.empty());
    REQUIRE(plan.materials[0].opacity.empty());

    REQUIRE(plan.problems.size() == 2);
    REQUIRE(plan.problems[0].code == "material_broken");
    REQUIRE(plan.problems[0].severity == BuildSeverity::Warning);
    REQUIRE(plan.problems[0].object == "w5");
    REQUIRE(plan.problems[0].floor == "f1");
    REQUIRE(plan.problems[0].step == kCheckStep);
    REQUIRE(plan.problems[0].message.find("plaster") != std::string::npos);
    REQUIRE(plan.problems[0].message.find("The base color map is missing.") != std::string::npos);
    REQUIRE(plan.problems[1].code == "missing_material");
    REQUIRE(plan.problems[1].object.empty());
    REQUIRE(plan.problems[1].floor.empty());
    REQUIRE(plan.problems[1].message.find("red_brick") != std::string::npos);
    REQUIRE(plan.problems[1].message.find("wall_outside") != std::string::npos);
}

TEST_CASE("materials of stairs, slabs and roofs follow the rules and a missing one is reported once", "[core][build][materials]") {
    Project project = stairProject();
    project.settings.materials = MaterialDefaults{};
    const BuildPlan plan = makeBuildPlan(project, {}, [](std::string_view id) -> std::optional<BuildMaterialState> {
        if (id == "roof_tiles") return std::nullopt;
        BuildMaterialState state;
        state.material.id = std::string(id);
        state.material.baseColor = "D:/Library/" + std::string(id) + ".png";
        return state;
    });
    REQUIRE(plan.floorMaterials[0].stairs.size() == 1);
    REQUIRE(plan.floorMaterials[0].stairs[0].material == "oak_planks");
    REQUIRE(plan.floorMaterials[0].slab.edge == "red_brick");
    REQUIRE(plan.floorMaterials[0].slab.well == "white_paint");
    REQUIRE(plan.floorMaterials[0].slab.underside.empty()); // no undersides are built, so no material
    REQUIRE(plan.floorMaterials[1].roofs.size() == 1);
    REQUIRE(plan.floorMaterials[1].roofs[0].covering == "concrete");
    REQUIRE(plan.problems.empty());

    project.plan.roof.type = "gable";
    const BuildPlan gable = makeBuildPlan(project, {}, [](std::string_view id) -> std::optional<BuildMaterialState> {
        if (id == "roof_tiles") return std::nullopt;
        BuildMaterialState state;
        state.material.id = std::string(id);
        state.material.baseColor = "D:/Library/" + std::string(id) + ".png";
        return state;
    });
    REQUIRE(gable.floorMaterials[1].roofs[0].covering.empty());
    int missing = 0;
    for (const BuildProblem& p : gable.problems) missing += p.code == "missing_material" ? 1 : 0;
    REQUIRE(missing == 1);
}

TEST_CASE("a flat roof has a hull per covering piece and prisms for its parapet", "[core][build][collision][roofs]") {
    const Project project = stairProject();
    const BuildPlan plan = makeBuildPlan(project, {});
    const CollisionShape* roof = shapeOf(plan.collision[1], CollisionTargetKind::Roof, "f2");
    REQUIRE(roof);
    REQUIRE(roof->index == plan.floors[1].roofs[0].index);
    REQUIRE_FALSE(roof->hulls.empty());
    REQUIRE_FALSE(roof->pieces.empty());
    for (const std::vector<Vec3>& hull : roof->hulls) {
        REQUIRE(hull.size() >= 6);
        const std::size_t half = hull.size() / 2;
        for (std::size_t i = 0; i < half; ++i) {
            REQUIRE(hull[i].z - hull[i + half].z == Approx(kRoofThickness).margin(1e-9));
        }
    }
    for (const CollisionPiece& p : roof->pieces) {
        REQUIRE(isConvexRing(p.outline));
        REQUIRE(p.top > p.bottom);
    }
    REQUIRE(shapeOf(plan.collision[0], CollisionTargetKind::Roof) == nullptr);
}

TEST_CASE("the slots of stairs, slabs and roofs follow MaterialSlots.h", "[core][build][slots][stairs]") {
    Project project = stairProject();
    project.settings.materials = MaterialDefaults{};
    const BuildPlan flat = makeBuildPlan(project, {}, anyMaterial());
    REQUIRE(flat.floorMaterials[0].stairs[0].slot == "Stair");
    REQUIRE(flat.floorMaterials[0].slab.wellSlot == "Stair_Well");
    REQUIRE(flat.floorMaterials[1].roofs[0].coveringSlot == "Flat_Roof");
    REQUIRE(flat.floorMaterials[1].roofs[0].parapetSlot == "Exterior_Wall");
    REQUIRE_FALSE(flat.floorMaterials[1].roofs[0].parapet.empty());

    project.plan.roof.type = "gable";
    const BuildPlan gable = makeBuildPlan(project, {}, anyMaterial());
    const RoofMaterialIds& roof = gable.floorMaterials[1].roofs[0];
    REQUIRE(roof.coveringSlot == "Roof");
    REQUIRE_FALSE(roof.gable.empty());
    REQUIRE(roof.gableSlot == "Exterior_Wall");
    REQUIRE(roof.parapet.empty());
    REQUIRE(roof.glazing.empty());

    std::map<std::string, BuildSlot> table;
    for (const BuildSlot& slot : gable.materialSlots) table[slot.name] = slot;
    REQUIRE(table.count("Stair") == 1);
    REQUIRE(table.at("Stair").surface == "Stair");
    REQUIRE(table.at("Stair_Well").surface == "Wall_Inside");
    REQUIRE(table.at("Roof").surface == "Roof");
    for (const FloorMaterials& floor : gable.floorMaterials) {
        for (const StairMaterialId& stair : floor.stairs) REQUIRE(table.count(stair.slot) == 1);
        for (const RoofMaterialIds& r : floor.roofs) {
            for (const std::string* slot : {&r.coveringSlot, &r.undersideSlot, &r.edgeSlot, &r.gableSlot, &r.parapetSlot, &r.glazingSlot}) {
                REQUIRE(table.count(*slot) == 1);
            }
        }
        for (const std::string* slot : {&floor.slab.edgeSlot, &floor.slab.wellSlot, &floor.slab.undersideSlot}) {
            REQUIRE(table.count(*slot) == 1);
        }
    }
}

TEST_CASE("a part that is not built names no material", "[core][build][slots][stairs]") {
    Project project = stairProject();
    project.plan.floors[0].stairs.clear();
    const BuildPlan plan = makeBuildPlan(project, {}, anyMaterial());
    REQUIRE(plan.floorMaterials[0].slab.well.empty());
    REQUIRE(plan.floorMaterials[0].stairs.empty());
    for (const BuildSlot& slot : plan.materialSlots) REQUIRE(slot.name.rfind("Stair_Well_", 0) != 0);
}

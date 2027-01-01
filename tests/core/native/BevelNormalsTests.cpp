#include "StepTestSupport.h"

#include "native/steps/Bevel.h"
#include "native/steps/Normals.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <plynth/core/Project.h>

#include <map>
#include <set>
#include <tuple>
#include <utility>

namespace plynth {

using Catch::Approx;

namespace {

// What two segments of a rounding of width w take from a square corner of length 1: the corner's square less the two
// triangles of the arc, w * w * (1 - sin 45 degrees).
double cornerLoss(double w) { return w * w * (1.0 - std::sqrt(0.5)); }

// A box whose top and bottom are in the slot of the wall tops.
NativeMesh wallBox(Vec3 low, Vec3 high) {
    const NativeMesh box = test::boxMesh(low, high, "Wall");
    nativekit::Soup soup;
    for (std::size_t k = 0; k + 2 < box.indices.size(); k += 3) {
        soup.triangle(nativekit::toVec(box.positions[k]), nativekit::toVec(box.positions[k + 1]), nativekit::toVec(box.positions[k + 2]),
                      k < 12 ? "Wall_Top" : "Wall");
    }
    return soup.take("walls");
}

// A plan of one floor at height 0 with nothing but the slot of its wall tops.
BuildPlan onePlan() {
    BuildPlan plan;
    FloorBuild floor;
    floor.id = "f1";
    plan.floors.push_back(floor);
    FloorMaterials materials;
    materials.floor = "f1";
    materials.wallTopSlot = "Wall_Top";
    plan.floorMaterials.push_back(materials);
    return plan;
}

NativeWorkObject shellObject(const std::string& kind, NativeMesh mesh) {
    NativeWorkObject object;
    object.object = "f1_" + kind;
    object.kind = kind;
    object.id = "f1";
    object.floor = "f1";
    object.mesh = std::move(mesh);
    return object;
}

// Runs the bevel step on objects with a project's own width, or without one.
std::vector<NativeWorkObject> bevelled(const BuildPlan& plan, std::vector<NativeWorkObject> objects, std::optional<double> own,
                                       double buildWidth = 0.01) {
    Project project = makeNewProject();
    project.settings.look.bevel = own;
    NativeBuildInput input;
    input.plan = &plan;
    input.project = &project;
    input.settings.bevelWidth = buildWidth;
    NativeBuildContext context;
    context.input = &input;
    context.objects = std::move(objects);
    REQUIRE(test::runStep("bevel", context).ok());
    CHECK(context.problems.empty());
    return std::move(context.objects);
}

// True when a mesh has a corner at a height and a y.
bool hasPoint(const NativeMesh& mesh, double y, double z) {
    for (const std::uint32_t i : mesh.indices) {
        if (std::abs(mesh.positions[i].y - y) < 1e-5 && std::abs(mesh.positions[i].z - z) < 1e-5) {
            return true;
        }
    }
    return false;
}

}

TEST_CASE("walls are rounded by the project's own width, by the build's without one and not at all with 0") {
    const BuildPlan plan = onePlan();
    const double whole = 4.0 * 0.25 * 3.0;
    const auto volumeWith = [&](std::optional<double> own, double buildWidth) {
        const std::vector<NativeWorkObject> made = bevelled(plan, {shellObject("walls", wallBox({0, 0, 0}, {4, 0.25, 3}))}, own, buildWidth);
        CHECK(test::meshIsClosed(made[0].mesh));
        return test::meshVolume(made[0].mesh);
    };
    // Four upright corners 3 metres high; the tops and bottoms stay sharp.
    CHECK(volumeWith(std::nullopt, 0.01) == Approx(whole - 12.0 * cornerLoss(0.01)).margin(1e-5));
    CHECK(volumeWith(0.03, 0.01) == Approx(whole - 12.0 * cornerLoss(0.03)).margin(1e-5));
    CHECK(volumeWith(0.03, 0.0) == Approx(whole - 12.0 * cornerLoss(0.03)).margin(1e-5));
    CHECK(volumeWith(std::nullopt, 0.0) == Approx(whole).margin(1e-6));
}

TEST_CASE("a width that does not fit is halved until it does, down to the narrowest") {
    BuildPlan plan;
    nativekit::SlotLooks looks(plan);
    nativekit::BevelParams params;
    params.width = 0.05;
    params.skipRegion = [](Vec3 normal, const std::string&) { return std::abs(normal.z) > 0.9; };
    const double whole = 4.0 * 0.08 * 3.0;
    // The ends are 8 centimetres wide, so two roundings of 5 do not fit and two of 2.5 do.
    params.narrowest = 0.002;
    NativeMesh fitted = wallBox({0, 0, 0}, {4, 0.08, 3});
    REQUIRE(nativekit::bevelMesh(fitted, params, looks));
    CHECK(test::meshIsClosed(fitted));
    CHECK(test::meshVolume(fitted) == Approx(whole - 12.0 * cornerLoss(0.025)).margin(1e-5));
    params.narrowest = 0.0;
    NativeMesh sharp = wallBox({0, 0, 0}, {4, 0.08, 3});
    REQUIRE(nativekit::bevelMesh(sharp, params, looks));
    CHECK(test::meshVolume(sharp) == Approx(whole).margin(1e-6));
}

TEST_CASE("many edges that do not fit leave the rest of the mesh rounded") {
    BuildPlan plan;
    nativekit::SlotLooks looks(plan);
    nativekit::BevelParams params;
    params.width = 0.05;
    params.skipRegion = [](Vec3 normal, const std::string&) { return std::abs(normal.z) > 0.9; };
    // Twenty posts of 4 centimetres and one of 50 in one mesh: only the last has room for the rounding.
    nativekit::Soup soup;
    for (int i = 0; i < 21; ++i) {
        const double side = i < 20 ? 0.04 : 0.5;
        nativekit::appendMesh(soup, wallBox({double(i), 0, 0}, {i + side, side, 1}));
    }
    NativeMesh mesh = soup.take("posts");
    const double before = test::meshVolume(mesh);
    REQUIRE(nativekit::bevelMesh(mesh, params, looks));
    CHECK(test::meshIsClosed(mesh));
    CHECK(test::meshVolume(mesh) == Approx(before - 4.0 * cornerLoss(0.05)).margin(1e-4));
}

TEST_CASE("a slab rounds with the walls and keeps the edges a wall stands against sharp") {
    BuildPlan plan = onePlan();
    plan.floors[0].ceilingHeight = 3.0;
    WallSolid wall;
    wall.height = 3.0;
    wall.outline.points = {{0, 0}, {4, 0}, {4, 0.25}, {0, 0.25}};
    wall.outline.edges.resize(4);
    plan.floors[0].wallSolids = {wall};
    const auto slab = [] { return shellObject("slab", test::boxMesh({0, 0, 3}, {4, 4, 3.25}, "Slab")); };

    // With the build's width only the upright corners round.
    const NativeMesh plain = bevelled(plan, {slab()}, std::nullopt)[0].mesh;
    CHECK(test::meshIsClosed(plain));
    CHECK(test::meshVolume(plain) == Approx(4.0 - 4.0 * 0.25 * cornerLoss(0.01)).margin(5e-6));
    for (const Float3& p : plain.positions) CHECK((p.z == 3.0f || p.z == 3.25f));

    // With the project's own the free edges round too, but not the one over the wall.
    const NativeMesh own = bevelled(plan, {slab()}, 0.05)[0].mesh;
    INFO(test::openEdges(own));
    CHECK(test::meshIsClosed(own));
    CHECK(hasPoint(own, 0.0, 3.0));
    CHECK_FALSE(hasPoint(own, 4.0, 3.0));
    CHECK_FALSE(hasPoint(own, 0.0, 3.25));
}

TEST_CASE("a floor is carried on under the rounded corners of a wall with a width of the project's own") {
    const BuildPlan plan = onePlan();
    const auto objects = [] {
        nativekit::Soup floor;
        floor.quad({0, 0.25, 0}, {4, 0.25, 0}, {4, 2, 0}, {0, 2, 0}, "Room_Floor");
        return std::vector<NativeWorkObject>{shellObject("walls", wallBox({0, 0, 0}, {4, 0.25, 3})), shellObject("floor", floor.take("floor"))};
    };
    const auto areaOf = [](const NativeMesh& mesh) {
        double area = 0.0;
        for (std::size_t k = 0; k + 2 < mesh.indices.size(); k += 3) {
            const Vec3 a = nativekit::toVec(mesh.positions[mesh.indices[k]]);
            const Vec3 n = nativekit::cross(nativekit::toVec(mesh.positions[mesh.indices[k + 1]]) - a,
                                            nativekit::toVec(mesh.positions[mesh.indices[k + 2]]) - a);
            CHECK(n.z > 0.0);
            area += n.z / 2.0;
        }
        return area;
    };
    const NativeMesh same = bevelled(plan, objects(), std::nullopt)[1].mesh;
    CHECK(same.indices.size() == 6);
    // The two corners that touch the floor get two triangles each, as large as what the rounding took from the wall.
    const NativeMesh carried = bevelled(plan, objects(), 0.05)[1].mesh;
    CHECK(carried.indices.size() == 6 + 12);
    CHECK(carried.submeshes[0].indexCount == 18);
    CHECK(areaOf(carried) == Approx(4.0 * 1.75 + 2.0 * cornerLoss(0.05)).margin(1e-6));
}

TEST_CASE("the texture of a wall runs on round its rounded corners") {
    BuildPlan plan;
    nativekit::SlotLooks looks(plan);
    NativeMesh mesh = wallBox({0, 0, 0}, {4, 1, 3});
    mesh.uvs.emplace_back();
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        const Float3 p = mesh.positions[i];
        const Float3 n = mesh.normals[i];
        mesh.uvs[0].push_back(std::abs(n.z) > 0.5f ? Float2{p.x, p.y} : (std::abs(n.y) > 0.5f ? Float2{p.x, p.z} : Float2{p.y, p.z}));
    }
    nativekit::BevelParams params;
    params.width = 0.05;
    params.skipRegion = [](Vec3, const std::string& slot) { return slot == "Wall_Top"; };
    REQUIRE(nativekit::bevelMesh(mesh, params, looks));
    REQUIRE(mesh.uvs[0].size() == mesh.positions.size());
    std::map<std::pair<long long, long long>, std::set<long long>> across;
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        const Float3 p = mesh.positions[i];
        if (std::abs(mesh.normals[i].z) > 0.5f) {
            // The pieces beside the roundings belong to the top and the bottom.
            CHECK(mesh.uvs[0][i].x == Approx(p.x).margin(1e-4));
            CHECK(mesh.uvs[0][i].y == Approx(p.y).margin(1e-4));
            continue;
        }
        CHECK(mesh.uvs[0][i].y == Approx(p.z).margin(1e-4));
        across[{std::llround(p.x * 1e3), std::llround(p.y * 1e3)}].insert(std::llround(mesh.uvs[0][i].x * 1e3));
    }
    // Each corner has a line where the rounding starts, one in its middle and one where it ends. Only one of the three may
    // show a break in the texture.
    CHECK(across.size() == 12);
    int breaks = 0;
    for (const auto& [place, values] : across) breaks += values.size() > 1 ? 1 : 0;
    CHECK(breaks <= 4);
}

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

namespace {

// Runs the normals step on one object, with the look's weighted normals on or off.
NativeMesh afterNormals(const BuildPlan& plan, const std::string& kind, const NativeMesh& mesh, bool weighted) {
    Project project;
    project.settings.look.weightedNormals = weighted;
    NativeBuildInput input;
    input.plan = &plan;
    input.project = &project;
    NativeBuildContext context;
    context.input = &input;
    NativeWorkObject object;
    object.kind = kind;
    object.floor = "f1";
    object.mesh = mesh;
    context.objects.push_back(object);
    REQUIRE(test::runStep("normals", context).ok());
    return context.objects[0].mesh;
}

// Upright faces 3 m high along a line of points, and the ring of wall edges under them. The last point closes the ring.
NativeMesh facesAlong(const std::vector<Vec2>& line) {
    nativekit::Soup soup;
    for (std::size_t i = 0; i + 1 < line.size(); ++i) {
        const Vec2 a = line[i];
        const Vec2 b = line[i + 1];
        soup.quad({a.x, a.y, 0.0}, {b.x, b.y, 0.0}, {b.x, b.y, 3.0}, {a.x, a.y, 3.0}, "Wall");
    }
    return soup.take("walls");
}

// The largest angle in degrees between the normal of a corner and its triangle's own.
double largestLean(const NativeMesh& mesh) {
    double most = 0.0;
    for (std::size_t i = 0; i < mesh.indices.size(); ++i) {
        const std::size_t t = i / 3 * 3;
        const Vec3 flat = nativekit::triangleNormal(nativekit::toVec(mesh.positions[mesh.indices[t]]),
                                                    nativekit::toVec(mesh.positions[mesh.indices[t + 1]]),
                                                    nativekit::toVec(mesh.positions[mesh.indices[t + 2]]));
        const double c = nativekit::dot(flat, nativekit::toVec(mesh.normals[mesh.indices[i]]));
        most = std::max(most, std::acos(std::clamp(c, -1.0, 1.0)) * 180.0 / 3.14159265358979323846);
    }
    return most;
}

}

TEST_CASE("a low roof is flat to its ridge without weighted normals and rounds over it with them") {
    // Two slopes of 10 degrees that meet at 20 degrees on the ridge.
    const double rise = 4.0 * std::tan(10.0 * 3.14159265358979323846 / 180.0);
    nativekit::Soup soup;
    soup.quad({-4, 0, 0}, {0, 0, rise}, {0, 6, rise}, {-4, 6, 0}, "Roof");
    soup.quad({0, 0, rise}, {4, 0, 0}, {4, 6, 0}, {0, 6, rise}, "Roof");
    const NativeMesh roof = soup.take("roof");
    BuildPlan plan;
    CHECK(largestLean(afterNormals(plan, "roof", roof, false)) < 0.1);
    CHECK(largestLean(afterNormals(plan, "roof", roof, true)) > 6.0);
    // The rounded front of thatch is smooth either way.
    CHECK(largestLean(afterNormals(plan, "roof_thatch", roof, false)) > 6.0);
}

TEST_CASE("without weighted normals only a curved wall shades smooth, not two straight walls with a slight bend") {
    // Three segments that turn 10 degrees each.
    const double step = 10.0 * 3.14159265358979323846 / 180.0;
    std::vector<Vec2> line{{0.0, 0.0}};
    for (int i = 0; i < 3; ++i) {
        line.push_back({line.back().x + std::cos(i * step), line.back().y + std::sin(i * step)});
    }
    const NativeMesh faces = facesAlong(line);
    WallSolid solid;
    solid.height = 3.0;
    solid.outline.points = line;
    WallEdge side;
    side.wall = "w1";
    side.side = WallSide::Right;
    WallEdge end;
    end.wall = "w1";
    solid.outline.edges = {side, side, side, end};
    BuildPlan plan;
    FloorBuild floor;
    floor.id = "f1";
    floor.wallSolids.push_back(solid);
    plan.floors.push_back(floor);
    CHECK(largestLean(afterNormals(plan, "walls", faces, false)) == Approx(5.0).margin(0.2));

    // The same faces as three straight walls of their own.
    plan.floors[0].wallSolids[0].outline.edges[1].wall = "w2";
    plan.floors[0].wallSolids[0].outline.edges[2].wall = "w3";
    CHECK(largestLean(afterNormals(plan, "walls", faces, false)) < 0.1);
    CHECK(largestLean(afterNormals(plan, "walls", faces, true)) > 3.0);
}

}

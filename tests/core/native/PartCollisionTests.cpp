#include "StepTestSupport.h"

#include "native/AssetHulls.h"
#include "native/steps/CollisionRules.h"
#include "native/steps/MeshShapes.h"
#include "native/steps/PartShapes.h"

#include <plynth/core/native/NativeChecks.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <numbers>
#include <utility>

namespace plynth {

using Catch::Approx;

namespace {

// Whether a point lies in the convex hull of points or on it: no plane through three of them has all of them on one side
// and the point on the other.
bool covers(const std::vector<Vec3>& hull, Vec3 point) {
    for (std::size_t i = 0; i < hull.size(); ++i) {
        for (std::size_t j = i + 1; j < hull.size(); ++j) {
            for (std::size_t k = j + 1; k < hull.size(); ++k) {
                const Vec3 n = nativekit::normalized(nativekit::cross(hull[j] - hull[i], hull[k] - hull[i]));
                if (nativekit::length(n) < 0.5) {
                    continue;
                }
                double low = 0.0, high = 0.0;
                for (const Vec3& q : hull) {
                    low = std::min(low, nativekit::dot(n, q - hull[i]));
                    high = std::max(high, nativekit::dot(n, q - hull[i]));
                }
                const double at = nativekit::dot(n, point - hull[i]);
                if ((high < 1e-6 && at > 1e-6) || (low > -1e-6 && at < -1e-6)) {
                    return false;
                }
            }
        }
    }
    return !hull.empty();
}

bool covers(const std::vector<Float3>& hull, Vec3 point) {
    std::vector<Vec3> points;
    for (const Float3& p : hull) {
        points.push_back(nativekit::toVec(p));
    }
    return covers(points, point);
}

template <typename Hull>
bool anyCovers(const std::vector<Hull>& hulls, Vec3 point) {
    return std::any_of(hulls.begin(), hulls.end(), [&](const Hull& hull) { return covers(hull, point); });
}

// Whether a point lies in a piece raised from its outline.
bool anyCovers(const std::vector<CollisionPiece>& pieces, Vec3 point) {
    return std::any_of(pieces.begin(), pieces.end(), [&](const CollisionPiece& piece) {
        std::vector<Vec3> hull;
        for (const double z : {piece.bottom, piece.top}) {
            for (const Vec2& p : piece.outline) {
                hull.push_back({p.x, p.y, z});
            }
        }
        return covers(hull, point);
    });
}

double areaOf(const std::vector<CollisionPiece>& pieces) {
    double area = 0.0;
    for (const CollisionPiece& piece : pieces) {
        area += nativekit::ringArea(piece.outline);
    }
    return area;
}

// An outline in x and z pushed from y0 to y1 as one closed solid.
NativeMesh pushedOutline(const std::vector<Vec2>& ring, double y0, double y1) {
    nativekit::Soup soup;
    const auto at = [&](std::size_t i, double y) { return Vec3{ring[i % ring.size()].x, y, ring[i % ring.size()].y}; };
    for (const nativekit::Tri& t : nativekit::triangulate({ring})) {
        soup.triangle(at(t[0], y0), at(t[1], y0), at(t[2], y0), "Wood");
        soup.triangle(at(t[0], y1), at(t[2], y1), at(t[1], y1), "Wood");
    }
    for (std::size_t i = 0; i < ring.size(); ++i) {
        soup.quad(at(i, y0), at(i, y1), at(i + 1, y1), at(i + 1, y0), "Wood");
    }
    return soup.take("pushed");
}

// Adds a library mesh to a scene as a placed part.
void place(NativeScene& scene, std::size_t mesh, const std::string& asset, const std::string& kind, const Id& id) {
    NativeInstance instance;
    instance.mesh = mesh;
    instance.kind = kind;
    instance.id = id;
    instance.floor = "f1";
    instance.library = NativeLibrarySource{asset, {}, {}};
    scene.instances.push_back(instance);
}

NativeMesh hashed(NativeMesh mesh, const std::string& name) {
    mesh.name = name;
    setMeshHash(mesh);
    return mesh;
}

// A plan of one floor, f1.
BuildPlan oneFloor() {
    BuildPlan plan;
    FloorBuild floor;
    floor.id = "f1";
    plan.floors.push_back(floor);
    return plan;
}

// Builds one part with the parts step and gives its object.
NativeWorkObject builtPart(const BuildPart& part) {
    BuildPlan plan = oneFloor();
    plan.floorParts.push_back(std::vector<BuildPart>{part});
    NativeBuildInput input;
    input.plan = &plan;
    NativeBuildContext context;
    context.input = &input;
    REQUIRE(test::runStep("parts", context).ok());
    REQUIRE(context.objects.size() == 1);
    return context.objects.front();
}

}

TEST_CASE("every kind of building part has a collision rule of its own", "[core][native][collision]") {
    std::vector<std::string> kinds{"item", "stair", "railing", "guard", "trim", "details"};
    for (const PartMaker* maker : allPartMakers()) {
        for (const std::string& kind : maker->kinds()) {
            kinds.push_back(kind);
        }
    }
    for (const std::string& kind : kinds) {
        INFO(kind);
        const nativecollision::CollisionRule* rule = nativecollision::findCollisionRule(kind);
        REQUIRE(rule != nullptr);
        CHECK_FALSE(rule->why.empty());
    }
    CHECK(nativecollision::findCollisionRule("no_such_kind") == nullptr);
    nativecollision::CollisionRule again;
    again.kind = "item";
    CHECK_FALSE(nativecollision::registerCollisionRule(again));
}

TEST_CASE("cladding leaves the doorway and the window in it open", "[core][native][collision]") {
    // The outside face of 4 x 2.7 m cladding that looks toward -y, with a 0.9 x 2.1 m door and a 0.6 x 1 m window.
    BuildPart part;
    part.object = "f1_z1_Cladding";
    part.kind = "cladding";
    part.id = "z1";
    PartFace face;
    face.slot = "Cladding";
    for (const Vec2 p : {Vec2{0, 0}, Vec2{1.5, 0}, Vec2{1.5, 2.1}, Vec2{2.4, 2.1}, Vec2{2.4, 0}, Vec2{4, 0}, Vec2{4, 2.7}, Vec2{0, 2.7}}) {
        face.outline.push_back({p.x, -0.15, p.y});
    }
    face.holes.push_back(std::vector<Vec3>{{3.0, -0.15, 1.0}, {3.0, -0.15, 2.0}, {3.6, -0.15, 2.0}, {3.6, -0.15, 1.0}});
    part.faces.push_back(face);
    const NativeWorkObject made = builtPart(part);
    CHECK(made.collision.empty());
    REQUIRE_FALSE(made.hulls.empty());
    CHECK_FALSE(anyCovers(made.hulls, {1.95, -0.14, 1.0}));
    CHECK_FALSE(anyCovers(made.hulls, {3.3, -0.14, 1.5}));
    CHECK(anyCovers(made.hulls, {0.5, -0.14, 1.0}));
    CHECK(anyCovers(made.hulls, {1.95, -0.14, 2.4}));
    CHECK(anyCovers(made.hulls, {3.3, -0.14, 0.5}));
    CHECK(anyCovers(made.hulls, {3.8, -0.14, 1.5}));
    // The plates reach 2 cm behind the face and nowhere in front of it.
    for (const std::vector<Vec3>& hull : made.hulls) {
        for (const Vec3& p : hull) {
            CHECK(p.y >= -0.15 - 1e-9);
            CHECK(p.y <= -0.13 + 1e-9);
        }
    }
}

TEST_CASE("a false ceiling leaves the stair well above it open and stays in an L shaped room", "[core][native][collision]") {
    BuildPart part;
    part.object = "f1_r1_FalseCeiling";
    part.kind = "false_ceiling";
    part.id = "r1";
    PartPrism board;
    board.slot = "Ceiling";
    board.bottom = 2.4;
    board.top = 2.42;
    board.outline = {{0, 0}, {5, 0}, {5, 4}, {0, 4}};
    PartPrism pierced = board;
    pierced.holes.push_back(std::vector<Vec2>{{2, 0.5}, {2, 3.5}, {3, 3.5}, {3, 0.5}});
    part.prisms.push_back(pierced);
    const NativeWorkObject well = builtPart(part);
    CHECK(areaOf(well.collision) == Approx(5.0 * 4.0 - 1.0 * 3.0));
    CHECK_FALSE(anyCovers(well.collision, {2.5, 2.0, 2.41}));
    CHECK(anyCovers(well.collision, {1.0, 2.0, 2.41}));

    part.prisms[0] = board;
    part.prisms[0].outline = {{0, 0}, {5, 0}, {5, 2}, {2, 2}, {2, 4}, {0, 4}};
    const NativeWorkObject corner = builtPart(part);
    CHECK(areaOf(corner.collision) == Approx(5.0 * 2.0 + 2.0 * 2.0));
    CHECK_FALSE(anyCovers(corner.collision, {4.0, 3.0, 2.41}));

    // The round hole of a lamp is cut as the 8 cm square round it: four pieces, not one for each of its corners.
    part.prisms[0] = board;
    std::vector<Vec2> round;
    for (int i = 0; i < 24; ++i) {
        const double a = -i * std::numbers::pi / 12.0;
        round.push_back({2.5 + 0.04 * std::cos(a), 2.0 + 0.04 * std::sin(a)});
    }
    part.prisms[0].holes.push_back(round);
    const NativeWorkObject lamp = builtPart(part);
    CHECK(lamp.collision.size() == 4);
    CHECK(areaOf(lamp.collision) == Approx(20.0 - 0.08 * 0.08).margin(1e-6));
    CHECK_FALSE(anyCovers(lamp.collision, {2.5, 2.0, 2.41}));
}

TEST_CASE("a part keeps the plan's own collision, except one whose plan block closes a room", "[core][native][collision]") {
    BuildPart part;
    part.object = "f1_c1_Column";
    part.kind = "column";
    part.id = "c1";
    PartPrism floor;
    floor.slot = "Wall";
    floor.outline = {{0, 0}, {2, 0}, {2, 1}, {0, 1}};
    floor.bottom = 0.0;
    floor.top = 0.2;
    part.prisms.push_back(floor);
    part.collision.push_back(CollisionPiece{floor.outline, 0.0, 2.5});
    const NativeWorkObject column = builtPart(part);
    REQUIRE(column.collision.size() == 1);
    CHECK(column.collision[0].top == 2.5);

    part.kind = "bay_window";
    const NativeWorkObject bay = builtPart(part);
    REQUIRE(bay.collision.size() == 1);
    CHECK(bay.collision[0].top == 0.2);

    part.kind = "decal";
    part.collision.clear();
    const NativeWorkObject decal = builtPart(part);
    CHECK(decal.collision.empty());
    CHECK(decal.hulls.empty());
}

TEST_CASE("a rail whose posts and panels are all assets is no failed part", "[core][native][collision]") {
    BuildPart part;
    part.object = "f1_v1_VoidRailing";
    part.kind = "void_railing";
    part.id = "v1";
    part.collision.push_back(CollisionPiece{{{0, 0}, {2, 0}, {2, 0.1}, {0, 0.1}}, 0.0, 1.0});
    BuildPlan plan = oneFloor();
    plan.floorParts.push_back(std::vector<BuildPart>{part});
    NativeBuildInput input;
    input.plan = &plan;
    NativeBuildContext context;
    context.input = &input;
    REQUIRE(test::runStep("parts", context).ok());
    CHECK(context.objects.empty());
    CHECK(context.problems.empty());
}

TEST_CASE("skirting round a room gives a hull for each side and leaves the room open", "[core][native][collision]") {
    Sweep skirting;
    skirting.closed = true;
    const auto section = [](double x, double y, double inX, double inY) {
        return std::vector<Vec3>{{x, y, 0.0}, {x + inX * 0.02, y + inY * 0.02, 0.0}, {x + inX * 0.02, y + inY * 0.02, 0.1}, {x, y, 0.1}};
    };
    skirting.sections = {section(0, 0, 1, 1), section(4, 0, -1, 1), section(4, 4, -1, -1), section(0, 4, 1, -1)};
    std::vector<std::vector<Vec3>> hulls;
    nativecollision::addSweepShape(skirting, hulls);
    CHECK(hulls.size() == 4);
    CHECK_FALSE(anyCovers(hulls, {2.0, 2.0, 0.05}));
    CHECK(anyCovers(hulls, {2.0, 0.01, 0.05}));
    CHECK(anyCovers(hulls, {3.99, 2.0, 0.05}));
}

TEST_CASE("a profile with a deep hollow keeps the hollow open", "[core][native][collision]") {
    Sweep ledge;
    const auto section = [](double y) {
        return std::vector<Vec3>{{0, y, 0}, {0.3, y, 0}, {0.3, y, 0.1}, {0.1, y, 0.1}, {0.1, y, 0.3}, {0, y, 0.3}};
    };
    ledge.sections = {section(0.0), section(2.0)};
    std::vector<std::vector<Vec3>> hulls;
    nativecollision::addSweepShape(ledge, hulls);
    CHECK_FALSE(anyCovers(hulls, {0.15, 1.0, 0.15}));
    CHECK(anyCovers(hulls, {0.05, 1.0, 0.2}));
    CHECK(anyCovers(hulls, {0.2, 1.0, 0.05}));
}

TEST_CASE("shapes that follow a door surround keep the doorway its full width", "[core][native][collision]") {
    // Legs 0.1 m wide and a 0.1 m head round a doorway 0.8 m wide and 2 m high, 0.1 m deep.
    const NativeMesh mesh = pushedOutline({{0, 0}, {0.1, 0}, {0.1, 2.0}, {0.9, 2.0}, {0.9, 0}, {1.0, 0}, {1.0, 2.1}, {0, 2.1}}, 0.0, 0.1);
    REQUIRE(test::meshIsClosed(mesh));
    const std::vector<std::vector<Float3>> shapes = nativecollision::followShapes(mesh);
    REQUIRE_FALSE(shapes.empty());
    CHECK(shapes.size() < 100);
    for (const std::vector<Float3>& shape : shapes) {
        float lowX = 1e9f, highX = -1e9f, lowZ = 1e9f;
        for (const Float3& p : shape) {
            lowX = std::min(lowX, p.x);
            highX = std::max(highX, p.x);
            lowZ = std::min(lowZ, p.z);
        }
        const bool head = lowZ >= 2.0f - 1e-3f;
        const bool leg = highX <= 0.1f + 1e-3f || lowX >= 0.9f - 1e-3f;
        CHECK((head || leg));
    }
    CHECK(anyCovers(shapes, {0.05, 0.005, 1.0}));
    CHECK(anyCovers(shapes, {0.95, 0.005, 1.0}));
    CHECK(anyCovers(shapes, {0.5, 0.005, 2.05}));
    // One hull round it would close the doorway.
    CHECK(covers(nativecollision::hullShape(mesh), {0.5, 0.05, 1.0}));
}

TEST_CASE("separate solid steps give one hull each, and a flat mesh has no hull", "[core][native][collision]") {
    nativekit::Soup soup;
    nativekit::appendMesh(soup, test::boxMesh({0, 0, 0}, {1, 0.3, 0.2}, "Wood"));
    nativekit::appendMesh(soup, test::boxMesh({0, 0.3, 0.2}, {1, 0.6, 0.4}, "Wood"));
    const std::vector<std::vector<Float3>> shapes = nativecollision::followShapes(soup.take("steps"));
    REQUIRE(shapes.size() == 2);
    CHECK(shapes[0].size() == 8);
    CHECK_FALSE(anyCovers(shapes, {0.5, 0.15, 0.3}));

    nativekit::Soup sheet;
    sheet.quad({0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}, "Wood");
    CHECK(nativecollision::hullShape(sheet.take("sheet")).empty());
}

TEST_CASE("a straight stair from the library gets the plan's slope, turned and placed with it", "[core][native][collision]") {
    // A 1 m wide stair climbing 2.7 m over 3 m, turned a quarter and moved to (5, 6).
    BuildPlan plan = oneFloor();
    const std::vector<Vec3> slope{{5, 6, 0}, {5, 7, 0}, {2, 6, 0}, {2, 7, 0}, {2, 6, 2.7}, {2, 7, 2.7}};
    CollisionShape stair;
    stair.kind = CollisionTargetKind::Stair;
    stair.id = "s1";
    stair.hulls.push_back(slope);
    plan.collision.push_back(std::vector<CollisionShape>{stair});
    NativeBuildInput input;
    input.plan = &plan;
    NativeBuildContext context;
    context.input = &input;
    context.scene.meshes = {hashed(test::boxMesh({0, 0, 0}, {1, 3, 2.7}, "Wood"), "SM_stair_steps"),
                            hashed(test::boxMesh({0, 0, 0}, {0.1, 3, 3.6}, "Wood"), "SM_stair_rail")};
    place(context.scene, 0, "stair_oak", "stair", "s1");
    place(context.scene, 1, "stair_oak", "stair", "s1");
    const NativeMatrix turned{0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 5, 6, 0, 1};
    for (NativeInstance& instance : context.scene.instances) {
        instance.transform = turned;
    }
    REQUIRE(test::runStep("collision", context).ok());

    CHECK(context.problems.empty());
    CHECK(context.counts.collision == 1);
    const NativeMesh& steps = context.scene.meshes[context.scene.instances[0].mesh];
    CHECK(steps.collision == AssemblyCollision::Ucx);
    CHECK(steps.name.rfind("SM_stair_steps_Slope_", 0) == 0);
    REQUIRE(steps.hulls.size() == 1);
    REQUIRE(steps.hulls[0].size() == slope.size());
    for (std::size_t i = 0; i < slope.size(); ++i) {
        const Float3& p = steps.hulls[0][i];
        CHECK(turned[0] * p.x + turned[4] * p.y + turned[12] == Approx(slope[i].x).margin(1e-3));
        CHECK(turned[1] * p.x + turned[5] * p.y + turned[13] == Approx(slope[i].y).margin(1e-3));
        CHECK(p.z == Approx(slope[i].z).margin(1e-3));
    }
    // In the stair's own frame the slope starts at its foot: nothing stands over the first step.
    CHECK_FALSE(anyCovers(steps.hulls, {0.5, 0.5, 1.0}));
    CHECK(anyCovers(steps.hulls, {0.5, 2.5, 1.0}));
    CHECK(context.scene.meshes[context.scene.instances[1].mesh].collision == AssemblyCollision::None);
}

TEST_CASE("a stair with no slope in the plan gets shapes that follow its steps", "[core][native][collision]") {
    BuildPlan plan = oneFloor();
    NativeBuildInput input;
    input.plan = &plan;
    NativeBuildContext context;
    context.input = &input;
    nativekit::Soup soup;
    for (int i = 0; i < 4; ++i) {
        nativekit::appendMesh(soup, test::boxMesh({0, 0.3 * i, 0.18 * i}, {1, 0.3 * i + 0.28, 0.18 * i + 0.04}, "Wood"));
    }
    context.scene.meshes = {hashed(soup.take("spiral"), "SM_spiral")};
    place(context.scene, 0, "spiral", "stair", "s1");
    REQUIRE(test::runStep("collision", context).ok());
    const NativeMesh& mesh = context.scene.meshes[0];
    CHECK(mesh.collision == AssemblyCollision::Ucx);
    CHECK(mesh.hulls.size() == 4);
    CHECK_FALSE(anyCovers(mesh.hulls, {0.5, 0.1, 0.4}));
}

TEST_CASE("an asset's own shapes win and its other parts get none", "[core][native][collision]") {
    BuildPlan plan = oneFloor();
    NativeBuildInput input;
    input.plan = &plan;
    NativeBuildContext context;
    context.input = &input;
    NativeMesh arch = test::boxMesh({0, 0, 0}, {2, 0.3, 2.5}, "Stone");
    for (const float x : {0.0f, 1.7f}) {
        std::vector<Float3> leg;
        for (const Float3& p : test::boxMesh({x, 0, 0}, {x + 0.3, 0.3, 2.5}, "Stone").positions) {
            if (std::find(leg.begin(), leg.end(), p) == leg.end()) {
                leg.push_back(p);
            }
        }
        arch.hulls.push_back(leg);
    }
    context.scene.meshes = {hashed(arch, "SM_arch_body"), hashed(test::boxMesh({0, 0, 2.5}, {2, 0.3, 2.6}, "Stone"), "SM_arch_cap")};
    place(context.scene, 0, "arch", "item", "i1");
    place(context.scene, 1, "arch", "item", "i1");
    REQUIRE(test::runStep("collision", context).ok());
    const NativeMesh& body = context.scene.meshes[0];
    CHECK(body.collision == AssemblyCollision::Ucx);
    CHECK(body.hulls.size() == 2);
    CHECK(body.name == "SM_arch_body");
    CHECK_FALSE(anyCovers(body.hulls, {1.0, 0.15, 1.0}));
    CHECK(context.scene.meshes[1].collision == AssemblyCollision::None);

    // The export check takes the two parts as one object that has collision.
    const std::vector<QualityCheckResult> results = runNativeQualityChecks(context.scene);
    const auto found = std::find_if(results.begin(), results.end(), [](const QualityCheckResult& r) { return r.id == "collision"; });
    REQUIRE(found != results.end());
    CHECK(found->status == QualityStatus::Pass);
}

TEST_CASE("one asset as furniture, as a pergola and as a post is three meshes", "[core][native][collision]") {
    BuildPlan plan = oneFloor();
    NativeBuildInput input;
    input.plan = &plan;
    NativeBuildContext context;
    context.input = &input;
    context.scene.meshes = {
        hashed(pushedOutline({{0, 0}, {0.1, 0}, {0.1, 2.0}, {1.9, 2.0}, {1.9, 0}, {2.0, 0}, {2.0, 2.2}, {0, 2.2}}, 0.0, 0.1), "SM_gate")};
    place(context.scene, 0, "gate", "item", "i1");
    place(context.scene, 0, "gate", "pergola", "p1");
    place(context.scene, 0, "gate", "column", "c1");
    place(context.scene, 0, "gate", "item", "i2");
    REQUIRE(test::runStep("collision", context).ok());
    const auto meshOf = [&](std::size_t i) -> const NativeMesh& { return context.scene.meshes[context.scene.instances[i].mesh]; };
    CHECK(context.scene.meshes.size() == 3);
    CHECK(meshOf(0).collision == AssemblyCollision::Box);
    CHECK(meshOf(0).name == "SM_gate");
    CHECK(context.scene.instances[3].mesh == context.scene.instances[0].mesh);
    CHECK(meshOf(1).collision == AssemblyCollision::Ucx);
    CHECK(meshOf(1).name == "SM_gate_Fitted");
    CHECK_FALSE(anyCovers(meshOf(1).hulls, {1.0, 0.05, 1.0}));
    CHECK(meshOf(2).name == "SM_gate_Hull");
    CHECK(meshOf(2).hulls.size() == 1);
    CHECK(meshOf(1).hash != meshOf(0).hash);
}

TEST_CASE("a mesh a door shows stays as it is when the same asset is also furniture", "[core][native][collision]") {
    BuildPlan plan = oneFloor();
    NativeBuildInput input;
    input.plan = &plan;
    NativeBuildContext context;
    context.input = &input;
    context.scene.meshes = {hashed(test::boxMesh({0, 0, 0}, {0.9, 0.05, 2.1}, "Wood"), "SM_leaf")};
    place(context.scene, 0, "leaf", "item", "i1");
    place(context.scene, 0, "leaf", "door", "d1");
    REQUIRE(test::runStep("collision", context).ok());
    const NativeMesh& item = context.scene.meshes[context.scene.instances[0].mesh];
    const NativeMesh& door = context.scene.meshes[context.scene.instances[1].mesh];
    CHECK(item.collision == AssemblyCollision::Box);
    CHECK(item.name == "SM_leaf_Solid");
    CHECK(door.collision == AssemblyCollision::None);
    CHECK(door.name == "SM_leaf");
}

TEST_CASE("the collision shapes of a model file become the asset's own when it converts", "[core][native][collision]") {
    const auto modelFile = [] {
        NativeScene made;
        made.meshes = {hashed(test::boxMesh({0, 0, 0}, {2, 0.3, 2.5}, "Stone"), "arch"),
                       hashed(test::boxMesh({0, 0, 0}, {0.3, 0.3, 2.5}, "Stone"), "leg")};
        const auto add = [&](std::size_t mesh, const std::string& name, double x) {
            NativeInstance instance;
            instance.mesh = mesh;
            instance.object = name;
            instance.transform[12] = x;
            made.instances.push_back(instance);
        };
        add(0, "arch", 1.0);
        add(1, "ucx_arch_01", 1.0);
        add(1, "ucx_arch_02", 2.7);
        return made;
    };
    NativeScene kept = modelFile();
    convert::takeCollisionShapes(kept);
    REQUIRE(kept.instances.size() == 1);
    REQUIRE(kept.meshes.size() == 1);
    REQUIRE(kept.meshes[0].hulls.size() == 2);
    // The second leg stands 1.7 m from the arch's own origin.
    CHECK(anyCovers(kept.meshes[0].hulls, {1.8, 0.1, 1.0}));
    CHECK_FALSE(anyCovers(kept.meshes[0].hulls, {1.0, 0.1, 1.0}));

    convert::dropOwnShapes(kept);
    CHECK(kept.meshes[0].hulls.empty());

    // A hollow triangle shape cannot stand as a hull, so none of them is kept, and none shows.
    NativeScene hollow = modelFile();
    hollow.instances[2].object = "arch_colonly";
    convert::takeCollisionShapes(hollow);
    REQUIRE(hollow.instances.size() == 1);
    CHECK(hollow.meshes[0].hulls.empty());

    NativeScene alone = modelFile();
    alone.instances.erase(alone.instances.begin());
    convert::takeCollisionShapes(alone);
    CHECK(alone.instances.size() == 2);
}

}

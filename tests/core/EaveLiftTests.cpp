#include "UprightHull.h"
#include "TestSupport.h"

#include <plynth/core/BuildGeometry.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/Collision.h>
#include <plynth/core/EaveLift.h>
#include <plynth/core/Project.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/Roofs.h>
#include <plynth/core/commands/RoofEaveCommands.h>

#include <nlohmann/json.hpp>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

// A 10 by 8 metre house of one room with the given roof type, pitch 30, overhang 0.5 and the given eave lift.
Project house(const std::string& type, double lift)
{
    Project p = makeNewProject();
    Floor& f = p.plan.floors[0];
    f.points = {{"p1", 0.0, 0.0, 0.0}, {"p2", 10.0, 0.0, 0.0}, {"p3", 10.0, 8.0, 0.0}, {"p4", 0.0, 8.0, 0.0}};
    const char* ends[4][2] = {{"p1", "p2"}, {"p2", "p3"}, {"p3", "p4"}, {"p4", "p1"}};
    Room room;
    room.id = "r1";
    for (int i = 0; i < 4; ++i) {
        Wall wall;
        wall.id = "w" + std::to_string(i + 1);
        wall.from = ends[i][0];
        wall.to = ends[i][1];
        wall.thickness = 0.2;
        f.walls.push_back(wall);
        room.walls.push_back(wall.id);
    }
    f.rooms = {room};
    p.plan.roof.type = type;
    p.plan.roof.pitch = 30.0;
    p.plan.roof.overhang = 0.5;
    p.plan.roof.eaveLift = lift;
    p.plan.roof.eaveCurve = 0.3;
    return p;
}

// Every roof face of the first floor.
std::vector<RoofFace> roofFaces(const Project& p)
{
    std::vector<RoofFace> out;
    for (const RoofBuild& roof : floorRoofs(p.plan, 0, floorElevations(p.plan)).roofs) {
        out.insert(out.end(), roof.faces.begin(), roof.faces.end());
    }
    return out;
}

// The area vector of a ring (Newell).
Vec3 normalOf(const std::vector<Vec3>& ring)
{
    Vec3 n;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec3& a = ring[i];
        const Vec3& b = ring[(i + 1) % ring.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n;
}

// Says whether every point of a face lies in one plane.
bool planar(const RoofFace& face)
{
    const Vec3 n = normalOf(face.outline);
    const double size = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
    if (!(size > 0.0)) return false;
    const Vec3& o = face.outline.front();
    for (const Vec3& p : face.outline) {
        if (std::fabs((n.x * (p.x - o.x) + n.y * (p.y - o.y) + n.z * (p.z - o.z)) / size) > 1e-6) return false;
    }
    return true;
}

// The area of a ring seen from above.
double ringArea(const std::vector<Vec3>& ring)
{
    double a = 0.0;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec3& p = ring[i];
        const Vec3& q = ring[(i + 1) % ring.size()];
        a += p.x * q.y - q.x * p.y;
    }
    return std::fabs(a) / 2.0;
}

// The area seen from above of every face of one part.
double areaSeen(const std::vector<RoofFace>& faces, RoofPart part)
{
    double total = 0.0;
    for (const RoofFace& face : faces) {
        if (face.part != part) continue;
        total += ringArea(face.outline);
        for (const std::vector<Vec3>& hole : face.holes) total -= ringArea(hole);
    }
    return total;
}

// Says whether a point lies inside a face seen from above.
bool insideSeen(const RoofFace& face, double x, double y)
{
    bool inside = false;
    const std::vector<Vec3>& ring = face.outline;
    for (std::size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++) {
        if ((ring[i].y > y) != (ring[j].y > y) &&
            x < (ring[j].x - ring[i].x) * (y - ring[i].y) / (ring[j].y - ring[i].y) + ring[i].x) {
            inside = !inside;
        }
    }
    return inside;
}

// The height of the plane of the first face of a part that holds a point seen from above.
std::optional<double> heightOn(const std::vector<RoofFace>& faces, RoofPart part, double x, double y)
{
    for (const RoofFace& face : faces) {
        if (face.part != part || !insideSeen(face, x, y)) continue;
        const Vec3 n = normalOf(face.outline);
        if (std::fabs(n.z) < 1e-9) continue;
        const Vec3& o = face.outline.front();
        return o.z - (n.x * (x - o.x) + n.y * (y - o.y)) / n.z;
    }
    return std::nullopt;
}

// The lowest point of every covering face.
double lowestCovering(const std::vector<RoofFace>& faces)
{
    double low = 1e300;
    for (const RoofFace& face : faces) {
        if (face.part != RoofPart::Covering) continue;
        for (const Vec3& p : face.outline) low = std::min(low, p.z);
    }
    return low;
}

// How high the covering stands at a point of its outlines. Empty when no covering face has that point.
std::optional<double> coveringAt(const std::vector<RoofFace>& faces, double x, double y)
{
    std::optional<double> z;
    for (const RoofFace& face : faces) {
        if (face.part != RoofPart::Covering) continue;
        for (const Vec3& p : face.outline) {
            if (std::fabs(p.x - x) < 1e-6 && std::fabs(p.y - y) < 1e-6) z = z ? std::max(*z, p.z) : p.z;
        }
    }
    return z;
}

// The corner of the eaves with the smallest x and y: from the lowest covering points.
std::pair<double, double> eavesCorner(const std::vector<RoofFace>& faces)
{
    const double low = lowestCovering(faces);
    double x = 1e300;
    double y = 1e300;
    for (const RoofFace& face : faces) {
        if (face.part != RoofPart::Covering) continue;
        for (const Vec3& p : face.outline) {
            if (std::fabs(p.z - low) > 1e-6) continue;
            x = std::min(x, p.x);
            y = std::min(y, p.y);
        }
    }
    return {x, y};
}

// The four corners of the eaves: from the lowest covering points, the smallest and largest x and y.
std::vector<std::pair<double, double>> eavesCorners(const std::vector<RoofFace>& faces)
{
    const double low = lowestCovering(faces);
    double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
    for (const RoofFace& face : faces) {
        if (face.part != RoofPart::Covering) continue;
        for (const Vec3& p : face.outline) {
            if (std::fabs(p.z - low) > 1e-6) continue;
            x0 = std::min(x0, p.x);
            x1 = std::max(x1, p.x);
            y0 = std::min(y0, p.y);
            y1 = std::max(y1, p.y);
        }
    }
    return {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
}

// The roof hulls of the first floor's collision.
std::vector<std::vector<Vec3>> roofHulls(const Project& p)
{
    std::vector<std::vector<Vec3>> out;
    const BuildPlan plan = makeBuildPlan(p, {});
    REQUIRE_FALSE(plan.collision.empty());
    for (const CollisionShape& shape : plan.collision[0]) {
        if (shape.kind != CollisionTargetKind::Roof) continue;
        for (const std::vector<Vec3>& hull : shape.hulls) {
            if (!test::isUprightHull(hull)) out.push_back(hull);
        }
    }
    return out;
}

// The outline seen from above of a set of points, anticlockwise.
std::vector<Vec2> outlineSeen(const std::vector<Vec3>& points)
{
    std::vector<Vec2> pts;
    for (const Vec3& p : points) pts.push_back({p.x, p.y});
    std::sort(pts.begin(), pts.end(), [](const Vec2& a, const Vec2& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    const auto turn = [](const Vec2& o, const Vec2& a, const Vec2& b) {
        return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
    };
    std::vector<Vec2> hull(2 * pts.size());
    std::size_t k = 0;
    for (const Vec2& q : pts) {
        while (k >= 2 && turn(hull[k - 2], hull[k - 1], q) <= 0.0) --k;
        hull[k++] = q;
    }
    const std::size_t lower = k + 1;
    for (std::size_t i = pts.size() - 1; i-- > 0;) {
        while (k >= lower && turn(hull[k - 2], hull[k - 1], pts[i]) <= 0.0) --k;
        hull[k++] = pts[i];
    }
    hull.resize(k - 1);
    return hull;
}

// Says whether a point lies inside or on an anticlockwise convex outline, give or take a hair.
bool insideConvex(const std::vector<Vec2>& outline, Vec2 p)
{
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const Vec2& a = outline[i];
        const Vec2& b = outline[(i + 1) % outline.size()];
        if ((b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x) < -1e-9) return false;
    }
    return true;
}

}

TEST_CASE("roof settings without a lift keep their faces", "[core][eaves][contract433]")
{
    RoofFace face;
    face.outline = {{0.0, 0.0, 3.0}, {1.0, 0.0, 3.0}, {1.0, 1.0, 3.0}};
    const std::vector<RoofFace> faces{face};
    CHECK(applyEaveLift(RoofInput{}, faces) == faces);
    CHECK(checkEaveLift(RoofSettings{}, "").ok());
    CHECK(kMaxEaveLift == 1.5);
}

TEST_CASE("the eave lift and curve are checked", "[core][eaves]")
{
    RoofSettings s;
    s.eaveLift = 1.5;
    s.eaveCurve = 0.5;
    CHECK(checkEaveLift(s, "").ok());
    s.eaveLift = 1.6;
    const Status high = checkEaveLift(s, "/roof");
    CHECK(high.code == ErrorCode::InvalidValue);
    CHECK(high.where == "/roof/eave_lift");
    s.eaveLift = -0.1;
    CHECK_FALSE(checkEaveLift(s, "").ok());
    s.eaveLift = 0.5;
    s.eaveCurve = 0.05;
    CHECK(checkEaveLift(s, "/roof").where == "/roof/eave_curve");
    s.eaveCurve = 0.6;
    CHECK_FALSE(checkEaveLift(s, "").ok());
    s.eaveCurve = std::nan("");
    CHECK_FALSE(checkEaveLift(s, "").ok());
}

TEST_CASE("only gable, hip and dutch gable roofs use the eave lift", "[core][eaves]")
{
    std::vector<std::string> lifting;
    for (const RoofType* type : allRoofTypes()) {
        if (type->usesEaveLift()) lifting.emplace_back(type->id());
    }
    std::sort(lifting.begin(), lifting.end());
    CHECK(lifting == std::vector<std::string>{"dutch_gable", "gable", "hip"});
}

TEST_CASE("a roof without a lift, or of a type that does not use it, keeps its faces", "[core][eaves]")
{
    Project curved = house("hip", 0.0);
    curved.plan.roof.eaveCurve = 0.5;
    CHECK(roofFaces(curved) == roofFaces(house("hip", 0.0)));
    for (const char* type : {"flat", "shed", "pyramid", "gambrel"}) {
        INFO(type);
        CHECK(roofFaces(house(type, 1.0)) == roofFaces(house(type, 0.0)));
    }
}

TEST_CASE("a hip roof with lifted eaves rises at the corners in small flat pieces", "[core][eaves]")
{
    const std::vector<RoofFace> plain = roofFaces(house("hip", 0.0));
    const std::vector<RoofFace> lifted = roofFaces(house("hip", 0.8));
    REQUIRE_FALSE(plain.empty());
    CHECK(lifted.size() > plain.size());

    const auto [cx, cy] = eavesCorner(plain);
    const std::optional<double> corner = coveringAt(lifted, cx, cy);
    REQUIRE(corner);
    CHECK(*corner == Approx(lowestCovering(plain) + 0.8).margin(1e-6));

    for (const RoofFace& face : lifted) {
        INFO(roofPartName(face.part));
        CHECK(planar(face));
    }
    CHECK(areaSeen(lifted, RoofPart::Covering) == Approx(areaSeen(plain, RoofPart::Covering)).margin(1e-3));
    CHECK(areaSeen(lifted, RoofPart::Underside) == Approx(areaSeen(plain, RoofPart::Underside)).margin(1e-3));

    bool rose = false;
    for (const RoofFace& face : lifted) {
        if (face.part != RoofPart::Covering) continue;
        bool raised = false;
        for (const Vec3& p : face.outline) {
            const std::optional<double> before = heightOn(plain, RoofPart::Covering, p.x, p.y);
            if (!before) continue;
            CHECK(p.z >= *before - 1e-6);
            if (p.z > *before + 1e-7) raised = true;
            if (p.z > *before + 0.4) rose = true;
        }
        if (!raised) continue;
        for (std::size_t i = 0; i < face.outline.size(); ++i) {
            const Vec3& a = face.outline[i];
            const Vec3& b = face.outline[(i + 1) % face.outline.size()];
            CHECK(std::hypot(b.x - a.x, b.y - a.y) <= 0.25 + 1e-9);
        }
    }
    CHECK(rose);
}

TEST_CASE("the middle of a long eave keeps its height", "[core][eaves]")
{
    const std::vector<RoofFace> plain = roofFaces(house("hip", 0.0));
    const std::vector<RoofFace> lifted = roofFaces(house("hip", 0.8));
    const double y = eavesCorner(plain).second + 0.05;
    const std::optional<double> before = heightOn(plain, RoofPart::Covering, 5.0, y);
    const std::optional<double> after = heightOn(lifted, RoofPart::Covering, 5.0, y);
    REQUIRE(before);
    REQUIRE(after);
    CHECK(*after == Approx(*before).margin(1e-9));
}

TEST_CASE("a gable roof lifts its eave corners and its gable fills keep their foot", "[core][eaves]")
{
    const std::vector<RoofFace> plain = roofFaces(house("gable", 0.0));
    const std::vector<RoofFace> lifted = roofFaces(house("gable", 0.6));
    double base = 1e300;
    for (const RoofFace& face : plain) {
        if (face.part != RoofPart::Gable) continue;
        for (const Vec3& p : face.outline) base = std::min(base, p.z);
    }
    REQUIRE(base < 1e299);
    double liftedBase = 1e300;
    for (const RoofFace& face : lifted) {
        CHECK(planar(face));
        if (face.part != RoofPart::Gable) continue;
        for (const Vec3& p : face.outline) liftedBase = std::min(liftedBase, p.z);
    }
    CHECK(liftedBase == Approx(base).margin(1e-9));
    const auto [cx, cy] = eavesCorner(plain);
    const std::optional<double> corner = coveringAt(lifted, cx, cy);
    REQUIRE(corner);
    CHECK(*corner == Approx(lowestCovering(plain) + 0.6).margin(1e-6));
    CHECK(areaSeen(lifted, RoofPart::Covering) == Approx(areaSeen(plain, RoofPart::Covering)).margin(1e-3));
}

TEST_CASE("a hip roof lifted more than its thickness is closed over the walls", "[core][eaves]")
{
    const auto fills = [](const std::vector<RoofFace>& faces) {
        return std::count_if(faces.begin(), faces.end(), [](const RoofFace& f) { return f.part == RoofPart::Gable; });
    };
    CHECK(fills(roofFaces(house("hip", 0.0))) == 0);
    CHECK(fills(roofFaces(house("hip", 1.2))) > 0);
}

TEST_CASE("SetEaveLiftCommand sets, refuses and undoes the lift", "[core][eaves][command]")
{
    Project p = house("hip", 0.0);
    SetEaveLiftCommand set(std::string(kRoofDefaultPartId), 0.9, 0.4);
    test::requireOk(set.apply(p));
    CHECK(p.plan.roof.eaveLift == 0.9);
    CHECK(p.plan.roof.eaveCurve == 0.4);
    test::requireOk(checkPlan(p.plan));
    set.undo(p);
    CHECK(p.plan.roof.eaveLift == 0.0);
    CHECK(p.plan.roof.eaveCurve == 0.3);

    CHECK(SetEaveLiftCommand("roof", 2.0, 0.3).apply(p).code == ErrorCode::InvalidValue);
    CHECK(SetEaveLiftCommand("roof", 0.5, 0.9).apply(p).code == ErrorCode::InvalidValue);
    CHECK(SetEaveLiftCommand("rf9", 0.5, 0.3).apply(p).code == ErrorCode::NotFound);
    CHECK(p.plan.roof.eaveLift == 0.0);

    RoofSection section;
    section.id = "rf1";
    section.floor = p.plan.floors[0].id;
    section.x = 5.0;
    section.y = 4.0;
    section.settings = p.plan.roof;
    p.plan.roofSections.push_back(section);
    test::requireOk(SetEaveLiftCommand("rf1", 0.4, 0.2).apply(p));
    CHECK(p.plan.roofSections[0].settings.eaveLift == 0.4);
}

TEST_CASE("an eave lift survives a save and a read", "[core][eaves][json]")
{
    Project p = house("gable", 0.7);
    p.plan.roof.eaveCurve = 0.25;
    const PlanRead back = planFromJson(planToJson(p.plan));
    test::requireOk(back.status);
    CHECK(back.plan.roof.eaveLift == 0.7);
    CHECK(back.plan.roof.eaveCurve == 0.25);
    CHECK(back.plan == p.plan);
}

TEST_CASE("every eave corner of a hip roof lifts by the same height", "[core][eaves]")
{
    const std::vector<RoofFace> plain = roofFaces(house("hip", 0.0));
    const std::vector<RoofFace> lifted = roofFaces(house("hip", 0.8));
    const double low = lowestCovering(plain);
    const std::vector<std::pair<double, double>> corners = eavesCorners(plain);
    const double cx = (corners[0].first + corners[2].first) / 2.0;
    const double cy = (corners[0].second + corners[2].second) / 2.0;
    // A point 0.3 m in along x and 0.1 m in along y from a corner rises the same at every corner, give or take the
    // grid the pieces are cut on.
    const auto inward = [&](double x, double y) {
        return heightOn(lifted, RoofPart::Covering, x + (x < cx ? 0.3 : -0.3), y + (y < cy ? 0.1 : -0.1));
    };
    const std::optional<double> first = inward(corners[0].first, corners[0].second);
    REQUIRE(first);
    for (const auto& [x, y] : corners) {
        INFO("corner " << x << ", " << y);
        const std::optional<double> corner = coveringAt(lifted, x, y);
        REQUIRE(corner);
        CHECK(*corner == Approx(low + 0.8).margin(1e-6));
        const std::optional<double> nearCorner = inward(x, y);
        REQUIRE(nearCorner);
        CHECK(*nearCorner == Approx(*first).margin(5e-3));
    }
}

TEST_CASE("the small pieces of lifted eaves share collision hulls that still cover them", "[core][eaves][collision]")
{
    const Project p = house("hip", 0.8);
    const std::vector<RoofFace> faces = roofFaces(p);
    std::size_t pieces = 0;
    for (const RoofFace& face : faces) {
        if (face.part == RoofPart::Covering && face.outline.size() == 3) ++pieces;
    }
    REQUIRE(pieces > 400);
    const std::vector<std::vector<Vec3>> hulls = roofHulls(p);
    INFO(hulls.size() << " hulls for " << pieces << " pieces");
    CHECK(hulls.size() * 4 < pieces);

    std::vector<std::vector<Vec2>> seen;
    for (const std::vector<Vec3>& hull : hulls) {
        REQUIRE(hull.size() >= 6);
        seen.push_back(outlineSeen(hull));
    }
    for (const RoofFace& face : faces) {
        if (face.part != RoofPart::Covering) continue;
        Vec2 middle{0.0, 0.0};
        for (const Vec3& q : face.outline) {
            middle.x += q.x / static_cast<double>(face.outline.size());
            middle.y += q.y / static_cast<double>(face.outline.size());
        }
        if (face.outline.size() != 3) continue;
        const bool covered = std::any_of(seen.begin(), seen.end(), [&](const std::vector<Vec2>& o) { return insideConvex(o, middle); });
        CHECK(covered);
    }

    for (const std::vector<Vec3>& hull : hulls) {
        const std::size_t half = hull.size() / 2;
        for (std::size_t i = 0; i < half; ++i) {
            CHECK(hull[half + i].x == hull[i].x);
            CHECK(hull[half + i].z == Approx(hull[i].z - kRoofThickness).margin(1e-9));
        }
    }
}

TEST_CASE("a roof without a lift keeps one collision hull for each covering piece", "[core][eaves][collision]")
{
    const Project p = house("hip", 0.0);
    std::size_t covering = 0;
    for (const RoofFace& face : roofFaces(p)) {
        if (face.part == RoofPart::Covering) ++covering;
    }
    CHECK(roofHulls(p).size() >= covering);
}

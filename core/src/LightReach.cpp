#include "plynth/core/LightReach.h"

#include "plynth/core/Geometry.h"
#include "plynth/core/LightOutput.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace plynth {

namespace {

// One wall face on the plan: an outline edge of a room.
struct Face {
    Vec2 a;
    Vec2 b;
};

// The outline edges of every room whose floor to ceiling span holds the height z.
std::vector<Face> facesAt(const GameplayData& data, double z)
{
    std::vector<Face> faces;
    for (const GameplayRoom& room : data.rooms) {
        if (z < room.floorZ - kRoomHeightSlack || z > room.ceilingZ + kRoomHeightSlack) continue;
        for (const WorldPolygon& polygon : room.polygons) {
            const std::vector<Vec2>& ring = polygon.outline;
            for (std::size_t i = 0; i < ring.size(); ++i) faces.push_back({ring[i], ring[(i + 1) % ring.size()]});
        }
    }
    return faces;
}

// The closest point of a face to a point.
Vec2 closestOn(const Face& face, const Vec2& p)
{
    const double dx = face.b.x - face.a.x;
    const double dy = face.b.y - face.a.y;
    const double length2 = dx * dx + dy * dy;
    double t = length2 > 0.0 ? ((p.x - face.a.x) * dx + (p.y - face.a.y) * dy) / length2 : 0.0;
    t = std::clamp(t, 0.0, 1.0);
    return {face.a.x + t * dx, face.a.y + t * dy};
}

// The distance from a point to a face.
double distanceTo(const Face& face, const Vec2& p)
{
    const Vec2 c = closestOn(face, p);
    return std::hypot(p.x - c.x, p.y - c.y);
}

// How far along a level unit direction from a point the ray meets a face, or empty when it misses.
std::optional<double> rayHits(const Face& face, const Vec2& from, const Vec2& direction)
{
    const double ex = face.b.x - face.a.x;
    const double ey = face.b.y - face.a.y;
    const double cross = direction.x * ey - direction.y * ex;
    if (std::abs(cross) < 1e-12) return std::nullopt;
    const double wx = face.a.x - from.x;
    const double wy = face.a.y - from.y;
    const double t = (wx * ey - wy * ex) / cross;
    const double u = (wx * direction.y - wy * direction.x) / cross;
    if (t <= 1e-6 || u < 0.0 || u > 1.0) return std::nullopt;
    return t;
}

// True when a point on the plan is inside the floor outline of any room.
bool insideAnyRoom(const GameplayData& data, const Vec2& p)
{
    for (const GameplayRoom& room : data.rooms) {
        for (const WorldPolygon& polygon : room.polygons) {
            if (insidePolygon(p, polygon.outline)) return true;
        }
    }
    return false;
}

// The distance from a point to the far corner of a room's box, floor to ceiling.
double farCorner(const GameplayRoom& room, const Vec3& at)
{
    const double dx = std::max(std::abs(at.x - room.boundsMin.x), std::abs(at.x - room.boundsMax.x));
    const double dy = std::max(std::abs(at.y - room.boundsMin.y), std::abs(at.y - room.boundsMax.y));
    const double dz = std::max(std::abs(at.z - room.floorZ), std::abs(at.z - room.ceilingZ));
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

}

double pieceRange(const GameplayData& data, const std::optional<Id>& room, const Vec3& at, const std::optional<Vec3>& facing,
                  double lumens)
{
    if (room) {
        for (const GameplayRoom& r : data.rooms) {
            if (r.id == *room) return lightRange(lumens, farCorner(r, at));
        }
    }
    double reach = std::min(lightReach(lumens), kOutdoorLightReach);
    const Vec2 from{at.x, at.y};
    double wall = std::numeric_limits<double>::infinity();
    const std::vector<Face> faces = facesAt(data, at.z);
    if (facing) {
        const double level = std::hypot(facing->x, facing->y);
        // A light that shines nearly straight up or down meets no wall in front of it.
        if (level > 0.2) {
            const Vec2 direction{facing->x / level, facing->y / level};
            for (const Face& face : faces) {
                if (const std::optional<double> hit = rayHits(face, from, direction)) wall = std::min(wall, *hit);
            }
        }
    } else {
        for (const Face& face : faces) wall = std::min(wall, distanceTo(face, from));
    }
    if (std::isfinite(wall)) reach = std::min(reach, wall + kWallWashMargin);
    return std::max(reach, kMinLightReach);
}

std::optional<Vec3> awayFromWall(const GameplayData& data, const Vec3& at)
{
    const Vec2 from{at.x, at.y};
    const Face* nearest = nullptr;
    double best = kWallMountDistance;
    const std::vector<Face> faces = facesAt(data, at.z);
    for (const Face& face : faces) {
        const double d = distanceTo(face, from);
        if (d <= best) {
            best = d;
            nearest = &face;
        }
    }
    if (!nearest) return std::nullopt;
    const Vec2 c = closestOn(*nearest, from);
    double x = from.x - c.x;
    double y = from.y - c.y;
    double length = std::hypot(x, y);
    if (length < 1e-4) {
        // On the face itself: its normal, turned away from the room a small step to that side would enter.
        const double ex = nearest->b.x - nearest->a.x;
        const double ey = nearest->b.y - nearest->a.y;
        const double el = std::hypot(ex, ey);
        if (el < 1e-9) return std::nullopt;
        x = ey / el;
        y = -ex / el;
        length = 1.0;
        if (insideAnyRoom(data, {from.x + x * 0.05, from.y + y * 0.05})) {
            x = -x;
            y = -y;
        }
    }
    return Vec3{x / length, y / length, 0.0};
}

}

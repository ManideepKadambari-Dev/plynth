#include "PartFaces.h"

#include "plynth/core/Geometry.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace plynth::nativekit {

namespace {

constexpr double kLineTolerance = 0.02;
constexpr double kEndTolerance = 0.01;
constexpr double kAlignment = 0.9;
constexpr double kSideLimit = 0.5;
constexpr double kNearestWall = 0.5;  // metres a face that lies on no wall line may be from the one it takes
constexpr double kNearestPlane = 0.3; // the same for a roof plane
constexpr double kTurnCost = 0.1;     // metres a face turned away from a line or plane counts as further off

// The distance of a point from a stretch of a line.
double distanceTo(Vec2 p, Vec2 a, Vec2 b)
{
    const Vec2 d{b.x - a.x, b.y - a.y};
    const double square = d.x * d.x + d.y * d.y;
    const double t = square > 1e-18 ? std::clamp(((p.x - a.x) * d.x + (p.y - a.y) * d.y) / square, 0.0, 1.0) : 0.0;
    return std::hypot(p.x - (a.x + d.x * t), p.y - (a.y + d.y * t));
}

// The distance of a point from a ring, 0 inside it.
double distanceToRing(Vec2 p, const std::vector<Vec2>& ring)
{
    if (ring.size() >= 3 && insidePolygon(p, ring)) return 0.0;
    double least = std::numeric_limits<double>::max();
    for (std::size_t i = 0; i < ring.size(); ++i) least = std::min(least, distanceTo(p, ring[i], ring[(i + 1) % ring.size()]));
    return least;
}

// A point without one of its axes.
Vec2 flat(Vec3 p, int drop)
{
    if (drop == 0) return {p.y, p.z};
    if (drop == 1) return {p.x, p.z};
    return {p.x, p.y};
}

// The Newell normal of a ring, not of unit length.
Vec3 ringNormal(const std::vector<Vec3>& ring)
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

}

PartFaces::PartFaces(const BuildPlan& plan, std::string_view kind, const Id& floor, int roofIndex, const std::vector<PartMatch>& matches)
{
    for (std::size_t i = 0; i < matches.size(); ++i) {
        const PartMatch& m = matches[i];
        const int entry = static_cast<int>(i);
        if (m.top) {
            if (top_ < 0) top_ = entry;
        } else if (!m.wall.empty()) {
            byWall_.emplace(std::make_pair(m.wall, m.side.value_or(WallSide::Left)), entry);
        } else if (!m.opening.empty()) {
            byOpening_.emplace(m.opening, entry);
        } else if (m.roofFace) {
            byRoofFace_.emplace(*m.roofFace, entry);
        } else if (!m.slot.empty()) {
            bySlot_.emplace(m.slot, entry);
        } else if (all_ < 0) {
            all_ = entry;
        }
    }
    const int at = floorIndex(plan, floor);
    if (at < 0) return;
    const FloorBuild& built = plan.floors[static_cast<std::size_t>(at)];

    if (kind == "walls" && (top_ >= 0 || !byWall_.empty())) {
        for (const WallSolid& solid : built.wallSolids) {
            std::vector<const WallRing*> rings{&solid.outline};
            for (const WallRing& hole : solid.holes) rings.push_back(&hole);
            for (const WallRing* ring : rings) {
                const std::size_t n = ring->points.size();
                if (ring->edges.size() != n) continue;
                for (std::size_t i = 0; i < n; ++i) {
                    const Vec2 a = ring->points[i];
                    const Vec2 b = ring->points[(i + 1) % n];
                    const double length = std::hypot(b.x - a.x, b.y - a.y);
                    if (length < 1e-6) continue;
                    const Vec2 d{(b.x - a.x) / length, (b.y - a.y) / length};
                    lines_.push_back({a, d, {d.y, -d.x}, length, ring->edges[i]});
                }
            }
        }
        for (const OpeningBuild& o : built.openings) {
            if (o.uncut) continue;
            Hole hole;
            hole.wall = o.wall;
            hole.centre = o.centre;
            hole.tangent = o.tangent;
            hole.right = o.right;
            hole.halfWidth = o.width / 2.0;
            hole.halfThickness = o.thickness / 2.0;
            // On a curved wall the ends of the hole lie off its middle's tangent by the rise of the arc.
            if (o.curve && o.curve->radius > hole.halfWidth) {
                hole.halfThickness += o.curve->radius - std::sqrt(o.curve->radius * o.curve->radius - hole.halfWidth * hole.halfWidth);
            }
            hole.halfThickness += std::fabs(o.shear) * (o.sill + o.height);
            hole.bottom = built.elevation + o.sill;
            hole.top = hole.bottom + o.height;
            holes_.push_back(std::move(hole));
        }
    } else if (kind == "thresholds" && !byOpening_.empty()) {
        for (const OpeningBuild& o : built.openings) {
            if (o.threshold.size() < 3) continue;
            Threshold t;
            t.opening = o.id;
            t.outline = o.threshold;
            for (const Vec2& p : o.threshold) {
                t.middle.x += p.x / static_cast<double>(o.threshold.size());
                t.middle.y += p.y / static_cast<double>(o.threshold.size());
            }
            thresholds_.push_back(std::move(t));
        }
    } else if (kind == "roof" && !byRoofFace_.empty()) {
        for (const RoofBuild& roof : built.roofs) {
            if (roof.index != roofIndex) continue;
            for (std::size_t f = 0; f < roof.faces.size(); ++f) {
                const std::vector<Vec3>& outline = roof.faces[f].outline;
                const Vec3 raw = ringNormal(outline);
                if (outline.size() < 3 || length(raw) < 1e-12) continue;
                Plane plane;
                plane.face = static_cast<int>(f);
                plane.normal = normalized(raw);
                plane.offset = dot(plane.normal, outline.front());
                const double ax = std::fabs(plane.normal.x), ay = std::fabs(plane.normal.y), az = std::fabs(plane.normal.z);
                plane.drop = az >= ax && az >= ay ? 2 : (ax >= ay ? 0 : 1);
                for (const Vec3& p : outline) plane.outline.push_back(flat(p, plane.drop));
                planes_.push_back(std::move(plane));
            }
        }
    }
}

// The side an end face takes: the side of the same wall whose faces look into the same room, else left.
WallSide PartFaces::sideOf(const EdgeLine& line) const
{
    if (line.edge.side) return *line.edge.side;
    if (!line.edge.room.empty()) {
        for (const EdgeLine& other : lines_) {
            if (other.edge.side && other.edge.wall == line.edge.wall && other.edge.room == line.edge.room) return *other.edge.side;
        }
    }
    return WallSide::Left;
}

int PartFaces::wallSideEntry(const Id& wall, WallSide side) const
{
    const auto found = byWall_.find({wall, side});
    return found == byWall_.end() ? -1 : found->second;
}

// The entry of a face of the walls. The faces an opening cut into its wall belong to the wall's left side.
int PartFaces::wallEntry(Vec3 mid, Vec3 normal) const
{
    const bool level = std::fabs(normal.z) >= kSideLimit;
    for (const Hole& hole : holes_) {
        const Vec2 from{mid.x - hole.centre.x, mid.y - hole.centre.y};
        const double u = from.x * hole.tangent.x + from.y * hole.tangent.y;
        const double w = from.x * hole.right.x + from.y * hole.right.y;
        if (std::fabs(u) > hole.halfWidth + kEndTolerance || std::fabs(w) > hole.halfThickness + kEndTolerance) continue;
        if (mid.z < hole.bottom - kEndTolerance || mid.z > hole.top + kEndTolerance) continue;
        if (!level && std::fabs(normal.x * hole.right.x + normal.y * hole.right.y) >= kSideLimit) continue;
        return wallSideEntry(hole.wall, WallSide::Left);
    }
    if (level) return top_;
    const double upright = std::hypot(normal.x, normal.y);
    if (upright < 1e-9) return -1;
    const EdgeLine* nearest = nullptr;
    double least = kNearestWall;
    for (const EdgeLine& line : lines_) {
        const double facing = (normal.x * line.outward.x + normal.y * line.outward.y) / upright;
        const double across = (mid.x - line.a.x) * line.outward.x + (mid.y - line.a.y) * line.outward.y;
        const double along = (mid.x - line.a.x) * line.direction.x + (mid.y - line.a.y) * line.direction.y;
        if (facing >= kAlignment && std::fabs(across) <= kLineTolerance && along >= -kEndTolerance && along <= line.length + kEndTolerance) {
            return wallSideEntry(line.edge.wall, sideOf(line));
        }
        if (facing <= 0.2) continue;
        const double off = std::hypot(across, along - std::clamp(along, 0.0, line.length)) + (1.0 - facing) * kTurnCost;
        if (off < least) {
            least = off;
            nearest = &line;
        }
    }
    return nearest ? wallSideEntry(nearest->edge.wall, sideOf(*nearest)) : -1;
}

// The entry of a threshold's face: the opening whose floor piece it is in, else the nearest one.
int PartFaces::thresholdEntry(Vec3 mid) const
{
    const Threshold* nearest = nullptr;
    double least = std::numeric_limits<double>::max();
    for (const Threshold& t : thresholds_) {
        const double off = distanceToRing({mid.x, mid.y}, t.outline);
        if (off < least) {
            least = off;
            nearest = &t;
        }
    }
    if (!nearest || least > kNearestWall) return -1;
    const auto found = byOpening_.find(nearest->opening);
    return found == byOpening_.end() ? -1 : found->second;
}

// The entry of a roof face: the plane of the section it lies on or is nearest to.
int PartFaces::roofEntry(Vec3 mid, Vec3 normal) const
{
    const Plane* nearest = nullptr;
    double least = kNearestPlane;
    for (const Plane& plane : planes_) {
        const double facing = dot(plane.normal, normal);
        if (facing <= 0.2) continue;
        const double off = std::fabs(dot(plane.normal, mid) - plane.offset) + distanceToRing(flat(mid, plane.drop), plane.outline) + (1.0 - facing) * kTurnCost;
        if (off < least) {
            least = off;
            nearest = &plane;
        }
    }
    if (!nearest) return -1;
    const auto found = byRoofFace_.find(nearest->face);
    return found == byRoofFace_.end() ? -1 : found->second;
}

int PartFaces::entryOf(Vec3 a, Vec3 b, Vec3 c, const std::string& slot) const
{
    const Vec3 mid = (a + b + c) * (1.0 / 3.0);
    int entry = -1;
    if (!lines_.empty()) {
        entry = wallEntry(mid, triangleNormal(a, b, c));
    } else if (!thresholds_.empty()) {
        entry = thresholdEntry(mid);
    } else if (!planes_.empty()) {
        entry = roofEntry(mid, triangleNormal(a, b, c));
    }
    if (entry >= 0) return entry;
    const auto named = bySlot_.find(slot);
    return named != bySlot_.end() ? named->second : all_;
}

int roofIndexOf(const std::string& object)
{
    const std::size_t at = object.rfind("_Roof_");
    if (at == std::string::npos) return -1;
    int index = 0;
    std::size_t i = at + 6;
    if (i >= object.size()) return -1;
    for (; i < object.size(); ++i) {
        if (object[i] < '0' || object[i] > '9') return -1;
        index = index * 10 + (object[i] - '0');
    }
    return index;
}

}

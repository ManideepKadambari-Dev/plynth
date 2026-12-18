#include "SurfacePlacement.h"

#include "StepKit.h"

#include "plynth/core/PartSlots.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace plynth::nativekit {

namespace {

constexpr double kLineTolerance = 0.02;
constexpr double kEndTolerance = 0.01;
constexpr double kAlignment = 0.9;
constexpr double kSideLimit = 0.5;

struct WallFace {
    Id wall;
    std::optional<WallSide> side;
    Id room;
};

// The wall edges of one floor, each with the line it stands on.
struct EdgeLine {
    Vec2 a;
    Vec2 direction;     // unit
    Vec2 outward;       // unit, to the right of the edge
    double length = 0.0;
    WallEdge edge;
};

std::vector<EdgeLine> edgeLines(const FloorBuild& floor) {
    std::vector<EdgeLine> lines;
    for (const WallSolid& solid : floor.wallSolids) {
        std::vector<const WallRing*> rings{&solid.outline};
        for (const WallRing& hole : solid.holes) {
            rings.push_back(&hole);
        }
        for (const WallRing* ring : rings) {
            const std::size_t n = ring->points.size();
            if (ring->edges.size() != n) {
                continue;
            }
            for (std::size_t i = 0; i < n; ++i) {
                const Vec2 a = ring->points[i];
                const Vec2 b = ring->points[(i + 1) % n];
                const double length = std::hypot(b.x - a.x, b.y - a.y);
                if (length < 1e-6) {
                    continue;
                }
                const Vec2 d{(b.x - a.x) / length, (b.y - a.y) / length};
                lines.push_back({a, d, {d.y, -d.x}, length, ring->edges[i]});
            }
        }
    }
    return lines;
}

// The side an end face or reveal takes: the side of the same wall whose faces look into the same room, else left.
WallSide sideOf(const EdgeLine& line, const std::vector<EdgeLine>& lines) {
    if (line.edge.side) {
        return *line.edge.side;
    }
    if (!line.edge.room.empty()) {
        for (const EdgeLine& other : lines) {
            if (other.edge.side && other.edge.wall == line.edge.wall && other.edge.room == line.edge.room) {
                return *other.edge.side;
            }
        }
    }
    return WallSide::Left;
}

// The undo of a placement on a point in metres, as the Blender build does it: shift back, then turn back.
void undoPlacement(double& u, double& v, double offsetU, double offsetV, double degrees) {
    u -= offsetU;
    v -= offsetV;
    if (degrees != 0.0) {
        const double angle = -degrees * 3.14159265358979323846 / 180.0;
        const double c = std::cos(angle);
        const double s = std::sin(angle);
        const double ru = u * c - v * s;
        const double rv = u * s + v * c;
        u = ru;
        v = rv;
    }
}

// Where a corner's metre UV goes so that the slot's own scaling gives what the surface asks for: the surface's
// placement is undone first and a surface tile size becomes a stretch about the slot's own placement.
Float2 place(Float2 uv, const SurfaceUv& surface, const SlotLook& look) {
    double u = uv.x;
    double v = uv.y;
    if (surface.offsetU != 0.0 || surface.offsetV != 0.0 || surface.rotation != 0.0) {
        undoPlacement(u, v, surface.offsetU, surface.offsetV, surface.rotation);
    }
    if (surface.tileSize && *surface.tileSize > 0.0) {
        const double k = look.tileWidth / *surface.tileSize;
        const double du = look.placed ? look.offsetU : 0.0;
        const double dv = look.placed ? look.offsetV : 0.0;
        u = k * (u - du) + du;
        v = k * (v - dv) + dv;
    }
    return {static_cast<float>(u), static_cast<float>(v)};
}

}

SurfacePlacements::SurfacePlacements(const BuildPlan& plan, const Project& project, const std::filesystem::path& projectFolder)
    : plan_(&plan) {
    if (project.plan.surfaceUvs.empty()) {
        return;
    }
    std::map<std::string, const SurfaceUv*> byName;
    for (const SurfaceUv& uv : project.plan.surfaceUvs) {
        byName[uv.slot] = &uv;
    }
    for (const PartSlot& slot : buildPartSlots(project.plan, projectFolder)) {
        const auto found = byName.find(slot.name);
        if (found != byName.end() && !slot.object.empty()) {
            entries_[slot.object].push_back({*found->second, slot.match});
        }
    }
}

void SurfacePlacements::apply(NativeWorkObject& object, SlotLooks& looks) const {
    const auto found = entries_.find(object.object);
    if (found == entries_.end()) {
        return;
    }
    const std::vector<Entry>& entries = found->second;
    NativeMesh& mesh = object.mesh;
    if (mesh.uvs.empty() || mesh.uvs[0].size() != mesh.positions.size()) {
        return;
    }

    // The lookups of one object, as the Blender export builds them: the first entry with each match.
    const Entry* top = nullptr;
    const Entry* all = nullptr;
    std::map<std::pair<Id, WallSide>, const Entry*> byWall;
    std::map<std::string, const Entry*> bySlot;
    for (const Entry& e : entries) {
        const PartMatch& m = e.match;
        if (m.top) {
            top = top ? top : &e;
        } else if (!m.wall.empty()) {
            byWall.emplace(std::make_pair(m.wall, m.side.value_or(WallSide::Left)), &e);
        } else if (!m.opening.empty() || m.roofFace) {
            continue;
        } else if (!m.slot.empty()) {
            bySlot.emplace(m.slot, &e);
        } else {
            all = all ? all : &e;
        }
    }

    std::vector<EdgeLine> lines;
    if (object.kind == "walls" && (top != nullptr || !byWall.empty())) {
        const int f = floorIndex(*plan_, object.floor);
        if (f >= 0) {
            lines = edgeLines(plan_->floors[static_cast<std::size_t>(f)]);
        }
    }

    const std::vector<std::string> slots = triangleSlots(mesh);
    for (std::size_t t = 0; t < mesh.indices.size() / 3; ++t) {
        const Vec3 a = toVec(mesh.positions[mesh.indices[t * 3]]);
        const Vec3 b = toVec(mesh.positions[mesh.indices[t * 3 + 1]]);
        const Vec3 c = toVec(mesh.positions[mesh.indices[t * 3 + 2]]);
        const Vec3 normal = triangleNormal(a, b, c);
        const Entry* chosen = nullptr;
        if (!lines.empty()) {
            if (std::abs(normal.z) >= kSideLimit) {
                chosen = top;
            } else {
                const Vec3 mid{(a.x + b.x + c.x) / 3.0, (a.y + b.y + c.y) / 3.0, 0.0};
                const double flat = std::hypot(normal.x, normal.y);
                for (const EdgeLine& line : lines) {
                    if (flat < 1e-9 || (normal.x * line.outward.x + normal.y * line.outward.y) / flat < kAlignment) {
                        continue;
                    }
                    const double across = (mid.x - line.a.x) * line.outward.x + (mid.y - line.a.y) * line.outward.y;
                    const double along = (mid.x - line.a.x) * line.direction.x + (mid.y - line.a.y) * line.direction.y;
                    if (std::abs(across) > kLineTolerance || along < -kEndTolerance || along > line.length + kEndTolerance) {
                        continue;
                    }
                    const auto hit = byWall.find({line.edge.wall, sideOf(line, lines)});
                    if (hit != byWall.end()) {
                        chosen = hit->second;
                    }
                    break;
                }
            }
        }
        if (chosen == nullptr) {
            const auto named = bySlot.find(slots[t]);
            chosen = named != bySlot.end() ? named->second : all;
        }
        if (chosen == nullptr) {
            continue;
        }
        const SlotLook& look = looks.of(slots[t]);
        for (int k = 0; k < 3; ++k) {
            Float2& uv = mesh.uvs[0][t * 3 + static_cast<std::size_t>(k)];
            uv = place(uv, chosen->uv, look);
        }
    }
}

}

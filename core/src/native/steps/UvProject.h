#pragma once

#include "StepKit.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace plynth::nativekit {

// An upright face whose normal is this close to a world axis (sine of the angle) is laid on that axis plane.
inline constexpr double kAxisTolerance = 0.01;
// A face whose normal leans this little up or down counts as upright.
inline constexpr double kUpright = 0.25;

// The UV, in metres, of a point of a face on the world plane the face's normal is closest to. along is the level
// unit direction of the wall or frame the face belongs to, when known (the same rule the Blender build uses).
inline Float2 projectUv(Vec3 point, Vec3 normal, const std::optional<Vec2>& along) {
    const double ax = std::abs(normal.x);
    const double ay = std::abs(normal.y);
    const double az = std::abs(normal.z);
    const bool turned = along && std::min(std::abs(along->x), std::abs(along->y)) > kAxisTolerance;
    const double levelLength = std::hypot(normal.x, normal.y);
    if (az <= kUpright && levelLength > 1e-9 &&
        std::min(std::abs(normal.x), std::abs(normal.y)) / levelLength > kAxisTolerance) {
        Vec2 tangent{-normal.y / levelLength, normal.x / levelLength};
        if (turned && std::abs(tangent.x * along->x + tangent.y * along->y) > 1.0 - 1e-4) {
            tangent = *along;
        } else if (tangent.x < 0.0 || (std::abs(tangent.x) < 1e-9 && tangent.y < 0.0)) {
            tangent = {-tangent.x, -tangent.y};
        }
        return {static_cast<float>(point.x * tangent.x + point.y * tangent.y), static_cast<float>(point.z)};
    }
    if (az >= ax && az >= ay) {
        if (turned) {
            return {static_cast<float>(point.x * along->x + point.y * along->y),
                    static_cast<float>(-point.x * along->y + point.y * along->x)};
        }
        return {static_cast<float>(point.x), static_cast<float>(point.y)};
    }
    if (ax >= ay) {
        return {static_cast<float>(point.y), static_cast<float>(point.z)};
    }
    return {static_cast<float>(point.x), static_cast<float>(point.z)};
}

}

#include <map>
#include "plynth/core/BuildJob.h"

namespace plynth::nativekit {

// How one slot's UVs go from metres to texture repeats: the material's tile size and its texture placement.
struct SlotLook {
    double tileWidth = 1.0;
    double tileHeight = 1.0;
    bool placed = false;
    double offsetU = 0.0;
    double offsetV = 0.0;
    double degrees = 0.0;
};

// Finds the look of slots in a build plan, once each.
class SlotLooks {
public:
    explicit SlotLooks(const BuildPlan& plan) : plan_(&plan) {}

    const SlotLook& of(const std::string& slot) {
        auto it = cache_.find(slot);
        if (it != cache_.end()) {
            return it->second;
        }
        SlotLook look;
        for (const BuildSlot& s : plan_->materialSlots) {
            if (s.name != slot || s.material.empty()) {
                continue;
            }
            for (const BuildMaterial& m : plan_->materials) {
                if (m.id != s.material) {
                    continue;
                }
                look.tileWidth = m.tileSize.width > 0.0 ? m.tileSize.width : 1.0;
                look.tileHeight = m.tileSize.height > 0.0 ? m.tileSize.height : 1.0;
                const double du = m.uvOffset ? (*m.uvOffset)[0] : 0.0;
                const double dv = m.uvOffset ? (*m.uvOffset)[1] : 0.0;
                const double deg = m.uvRotation ? *m.uvRotation : 0.0;
                if (du != 0.0 || dv != 0.0 || deg != 0.0) {
                    look.placed = true;
                    look.offsetU = du;
                    look.offsetV = dv;
                    look.degrees = deg;
                }
            }
        }
        return cache_.emplace(slot, look).first->second;
    }

private:
    const BuildPlan* plan_;
    std::map<std::string, SlotLook> cache_;
};

// Metres to texture repeats: the placement is undone first, then the tile size divides.
inline Float2 metresToTile(const SlotLook& look, Float2 uv) {
    double u = uv.x;
    double v = uv.y;
    if (look.placed) {
        u -= look.offsetU;
        v -= look.offsetV;
        if (look.degrees != 0.0) {
            const double a = -look.degrees * 3.14159265358979323846 / 180.0;
            const double c = std::cos(a);
            const double s = std::sin(a);
            const double ru = u * c - v * s;
            const double rv = u * s + v * c;
            u = ru;
            v = rv;
        }
    }
    return {static_cast<float>(u / look.tileWidth), static_cast<float>(v / look.tileHeight)};
}

}

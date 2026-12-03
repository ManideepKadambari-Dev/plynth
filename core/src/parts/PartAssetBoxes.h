#pragma once

#include "plynth/core/BuildParts.h"
#include "plynth/core/PartAssets.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

// Helpers the part makers share to give fitPartAsset its boxes and to take its answer.
namespace plynth::partassets {

// The box round world points whose front looks the way outward points (a world X and Y direction): its width runs
// across outward, its depth along it, its height from the lowest point to the highest. The box's own -y is outward.
inline PartAssetTarget boxAround(const std::vector<Vec3>& points, Vec2 outward)
{
    PartAssetTarget box;
    const double length = std::hypot(outward.x, outward.y);
    if (points.empty() || !(length > 1e-12)) return box;
    const Vec2 n{outward.x / length, outward.y / length};
    box.rotationZ = std::atan2(n.x, -n.y);
    const Vec2 a{std::cos(box.rotationZ), std::sin(box.rotationZ)};
    double s0 = 1e300, s1 = -1e300, t0 = 1e300, t1 = -1e300, z0 = 1e300, z1 = -1e300;
    for (const Vec3& p : points) {
        const double s = p.x * a.x + p.y * a.y;
        const double t = p.x * n.x + p.y * n.y;
        s0 = std::min(s0, s);
        s1 = std::max(s1, s);
        t0 = std::min(t0, t);
        t1 = std::max(t1, t);
        z0 = std::min(z0, p.z);
        z1 = std::max(z1, p.z);
    }
    const double sm = (s0 + s1) / 2.0;
    const double tm = (t0 + t1) / 2.0;
    box.base = {a.x * sm + n.x * tm, a.y * sm + n.y * tm, z0};
    box.width = s1 - s0;
    box.depth = t1 - t0;
    box.height = z1 - z0;
    return box;
}

// Every point of a sweep's sections.
inline std::vector<Vec3> sweepPoints(const Sweep& sweep)
{
    std::vector<Vec3> out;
    for (const std::vector<Vec3>& section : sweep.sections) out.insert(out.end(), section.begin(), section.end());
    return out;
}

// Every corner of a part's prisms and faces.
inline std::vector<Vec3> partPoints(const BuildPart& part)
{
    std::vector<Vec3> out;
    for (const PartPrism& prism : part.prisms) {
        for (const Vec2& p : prism.outline) {
            out.push_back({p.x, p.y, prism.bottom});
            out.push_back({p.x, p.y, prism.top});
        }
    }
    for (const PartFace& face : part.faces) out.insert(out.end(), face.outline.begin(), face.outline.end());
    for (const PartSweep& sweep : part.sweeps) {
        const std::vector<Vec3> points = sweepPoints(sweep.sweep);
        out.insert(out.end(), points.begin(), points.end());
    }
    return out;
}

// One box for each straight piece of a sweep: between each section and the next (and the last and the first for a
// closed sweep), its front to the right of the path seen from above, as the profile of a band or surround stands
// out to that side.
inline std::vector<PartAssetTarget> sweepPieceBoxes(const Sweep& sweep)
{
    std::vector<PartAssetTarget> out;
    const std::size_t n = sweep.sections.size();
    if (n < 2) return out;
    const auto centre = [](const std::vector<Vec3>& section) {
        Vec2 c{0.0, 0.0};
        for (const Vec3& p : section) {
            c.x += p.x;
            c.y += p.y;
        }
        const double k = section.empty() ? 0.0 : 1.0 / static_cast<double>(section.size());
        return Vec2{c.x * k, c.y * k};
    };
    const std::size_t pieces = sweep.closed ? n : n - 1;
    for (std::size_t i = 0; i < pieces; ++i) {
        const std::vector<Vec3>& a = sweep.sections[i];
        const std::vector<Vec3>& b = sweep.sections[(i + 1) % n];
        const Vec2 ca = centre(a);
        const Vec2 cb = centre(b);
        const Vec2 d{cb.x - ca.x, cb.y - ca.y};
        if (!(std::hypot(d.x, d.y) > 1e-9)) continue;
        std::vector<Vec3> points = a;
        points.insert(points.end(), b.begin(), b.end());
        out.push_back(boxAround(points, {d.y, -d.x}));
    }
    return out;
}

// Puts what a fit gave into a maker's output: its problems, and its placements when the asset replaces the role.
// Says whether Plynth's own pieces of the role are still to be built.
inline bool takeFit(PartAssetFitResult fitted, PartOutput& out)
{
    for (BuildProblem& problem : fitted.problems) out.problems.push_back(std::move(problem));
    if (fitted.usePlynthPart) return true;
    for (PartAssetPlacement& placement : fitted.placements) out.assets.push_back(std::move(placement));
    return false;
}

// A part_asset_cannot_fit warning for a part whose shape the asset's fit cannot take, for example a pergola that
// is not a rectangle.
inline BuildProblem cannotFitShape(const PartInput& input, const Id& part, const std::string& role, const std::string& assetId,
                                   const std::string& why)
{
    BuildProblem p;
    p.code = "part_asset_cannot_fit";
    p.severity = BuildSeverity::Warning;
    p.message = "The " + role + " of " + part + " uses the asset " + assetId + ", which cannot fit: " + why +
                " Plynth's own is built.";
    p.floor = input.floor ? input.floor->id : Id();
    p.object = part;
    p.step = std::string(kCheckStep);
    return p;
}

}

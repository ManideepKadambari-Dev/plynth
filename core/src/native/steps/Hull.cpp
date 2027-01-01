#include "Hull.h"

#include <algorithm>
#include <cmath>
#include <manifold/manifold.h>

namespace plynth::nativekit {

std::vector<Vec3> convexHullVertices(const std::vector<Vec3>& pts) {
    if (pts.size() < 4) {
        return pts;
    }
    std::vector<manifold::vec3> in;
    in.reserve(pts.size());
    for (const Vec3& p : pts) {
        in.emplace_back(p.x, p.y, p.z);
    }
    const manifold::Manifold hull = manifold::Manifold::Hull(in);
    if (hull.IsEmpty()) {
        return pts;
    }
    const manifold::MeshGL64 mesh = hull.GetMeshGL64();
    const std::size_t stride = static_cast<std::size_t>(mesh.numProp);
    std::vector<Vec3> out;
    out.reserve(mesh.vertProperties.size() / stride);
    for (std::size_t i = 0; i + 2 < mesh.vertProperties.size(); i += stride) {
        out.push_back({mesh.vertProperties[i], mesh.vertProperties[i + 1], mesh.vertProperties[i + 2]});
    }
    return out;
}

std::vector<Vec3> spreadPoints(const std::vector<Vec3>& points, std::size_t count) {
    if (points.size() <= count) {
        return points;
    }
    Vec3 centre{};
    for (const Vec3& p : points) {
        centre = centre + p * (1.0 / static_cast<double>(points.size()));
    }
    std::size_t first = 0;
    double most = -1.0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const double d = length(points[i] - centre);
        if (d > most) {
            most = d;
            first = i;
        }
    }
    std::vector<std::size_t> chosen{first};
    std::vector<double> nearest(points.size(), 1e300);
    while (chosen.size() < count) {
        std::size_t pick = 0;
        double far = -1.0;
        for (std::size_t i = 0; i < points.size(); ++i) {
            nearest[i] = std::min(nearest[i], length(points[i] - points[chosen.back()]));
            if (nearest[i] > far) {
                far = nearest[i];
                pick = i;
            }
        }
        chosen.push_back(pick);
    }
    std::vector<Vec3> out;
    for (std::size_t i : chosen) {
        out.push_back(points[i]);
    }
    return out;
}

}

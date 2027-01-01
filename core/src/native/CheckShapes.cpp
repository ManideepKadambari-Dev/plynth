#include "CheckShapes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace plynth {

namespace {

constexpr int kUvGrid = 256;
constexpr double kFlatHull = 1e-6;

using Direction = std::array<double, 3>;

Direction between(const Float3& a, const Float3& b)
{
    return {static_cast<double>(b.x) - a.x, static_cast<double>(b.y) - a.y, static_cast<double>(b.z) - a.z};
}

Direction crossed(const Direction& a, const Direction& b)
{
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

double lengthOf(const Direction& a)
{
    return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
}

}

bool uvsOverlap(const NativeMesh& mesh)
{
    if (mesh.uvs.empty() || mesh.uvs[0].size() != mesh.positions.size()) return false;
    const std::vector<Float2>& uv = mesh.uvs[0];
    std::vector<char> covered(static_cast<std::size_t>(kUvGrid) * kUvGrid, 0);
    const auto first = [](double v) { return static_cast<int>(std::clamp(std::floor(v * kUvGrid - 0.5), 0.0, static_cast<double>(kUvGrid))); };
    const auto last = [](double v) { return static_cast<int>(std::clamp(std::ceil(v * kUvGrid - 0.5), -1.0, kUvGrid - 1.0)); };
    for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        double u[3];
        double v[3];
        bool usable = true;
        for (std::size_t c = 0; c < 3; ++c) {
            const std::uint32_t index = mesh.indices[t + c];
            if (index >= uv.size() || !std::isfinite(uv[index].x) || !std::isfinite(uv[index].y)) {
                usable = false;
                break;
            }
            u[c] = uv[index].x;
            v[c] = uv[index].y;
        }
        if (!usable) continue;
        const double det = (v[1] - v[2]) * (u[0] - u[2]) + (u[2] - u[1]) * (v[0] - v[2]);
        if (std::abs(det) < 1e-14) continue;
        const int left = first(std::min({u[0], u[1], u[2]})), right = last(std::max({u[0], u[1], u[2]}));
        const int low = first(std::min({v[0], v[1], v[2]})), high = last(std::max({v[0], v[1], v[2]}));
        for (int y = low; y <= high; ++y) {
            const double py = (y + 0.5) / kUvGrid;
            for (int x = left; x <= right; ++x) {
                const double px = (x + 0.5) / kUvGrid;
                const double w1 = ((v[1] - v[2]) * (px - u[2]) + (u[2] - u[1]) * (py - v[2])) / det;
                const double w2 = ((v[2] - v[0]) * (px - u[2]) + (u[0] - u[2]) * (py - v[2])) / det;
                if (w1 <= 1e-9 || w2 <= 1e-9 || 1.0 - w1 - w2 <= 1e-9) continue;
                char& pixel = covered[static_cast<std::size_t>(y) * kUvGrid + static_cast<std::size_t>(x)];
                if (pixel) return true;
                pixel = 1;
            }
        }
    }
    return false;
}

bool hullIsFlat(const std::vector<Float3>& points)
{
    if (points.size() < 4) return true;
    // The farthest point from the first, the one farthest from the line through both, then the farthest from their plane.
    Direction along{};
    for (const Float3& p : points) {
        const Direction d = between(points[0], p);
        if (lengthOf(d) > lengthOf(along)) along = d;
    }
    const double reach = lengthOf(along);
    if (reach < kFlatHull) return true;
    Direction normal{};
    for (const Float3& p : points) {
        const Direction n = crossed(along, between(points[0], p));
        if (lengthOf(n) > lengthOf(normal)) normal = n;
    }
    const double size = lengthOf(normal);
    if (size / reach < kFlatHull) return true;
    double low = 0.0;
    double high = 0.0;
    for (const Float3& p : points) {
        const Direction d = between(points[0], p);
        const double off = (d[0] * normal[0] + d[1] * normal[1] + d[2] * normal[2]) / size;
        low = std::min(low, off);
        high = std::max(high, off);
    }
    return high - low < kFlatHull;
}

}

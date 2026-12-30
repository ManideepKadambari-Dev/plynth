#include "MeshShapes.h"

#include "Hull.h"

#include <manifold/manifold.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <numeric>
#include <unordered_map>
#include <utility>

namespace plynth::nativecollision {

namespace {

constexpr std::size_t kMostHullPoints = 64;
constexpr double kLeastVolume = 1e-6;   // cubic metres; a hull with less is flat
constexpr double kWeld = 1e-4;          // corners closer than this are one point
constexpr double kConvexSlack = 0.01;   // metres a corner may stand past a face of a piece that counts as convex
constexpr double kLeastPiece = 0.03;    // a separate piece smaller than this across is left out: a screw or a stud
constexpr double kCell = 0.05;          // metres, the size of the cells the faces are gathered in
constexpr double kLargestCell = 0.5;
constexpr double kThinnest = 0.02;      // a box is at least this thick
constexpr double kSameSide = 0.002;     // boxes whose sides differ by less are joined
constexpr std::size_t kMostShapes = 400;
constexpr std::size_t kMostProbes = 256;

using Point = std::array<double, 3>;
using Corners = std::array<std::uint32_t, 3>;

struct PlaceHash {
    std::size_t operator()(const std::array<long long, 3>& k) const
    {
        std::uint64_t h = 1469598103934665603ull;
        for (const long long v : k) h = (h ^ static_cast<std::uint64_t>(v)) * 1099511628211ull;
        return static_cast<std::size_t>(h ^ (h >> 32));
    }
};

// A mesh with its corners joined by place and its triangles sorted into separate pieces.
struct Pieces {
    std::vector<Point> points;
    std::vector<Corners> triangles;
    std::vector<std::vector<std::uint32_t>> pieces; // triangle numbers
    std::vector<char> closed;                       // for each piece
};

// Joins corners by place and finds the pieces: triangles that share an edge no other piece uses.
Pieces piecesOf(const NativeMesh& mesh)
{
    Pieces out;
    std::unordered_map<std::array<long long, 3>, std::uint32_t, PlaceHash> places;
    std::vector<std::uint32_t> pointOf(mesh.positions.size());
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        const Float3& p = mesh.positions[i];
        const std::array<long long, 3> key{std::llround(p.x / kWeld), std::llround(p.y / kWeld), std::llround(p.z / kWeld)};
        const auto [at, fresh] = places.emplace(key, static_cast<std::uint32_t>(out.points.size()));
        if (fresh) out.points.push_back({p.x, p.y, p.z});
        pointOf[i] = at->second;
    }
    for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        const Corners c{pointOf[mesh.indices[t]], pointOf[mesh.indices[t + 1]], pointOf[mesh.indices[t + 2]]};
        if (c[0] != c[1] && c[1] != c[2] && c[0] != c[2]) out.triangles.push_back(c);
    }

    struct Edge {
        std::array<std::uint32_t, 4> users{};
        std::uint32_t count = 0;
    };
    std::unordered_map<std::uint64_t, Edge> edges;
    edges.reserve(out.triangles.size() * 3 / 2);
    const auto edgeKey = [](std::uint32_t a, std::uint32_t b) {
        return (static_cast<std::uint64_t>(std::min(a, b)) << 32) | std::max(a, b);
    };
    for (std::uint32_t t = 0; t < out.triangles.size(); ++t) {
        for (std::size_t k = 0; k < 3; ++k) {
            Edge& edge = edges[edgeKey(out.triangles[t][k], out.triangles[t][(k + 1) % 3])];
            if (edge.count < edge.users.size()) edge.users[edge.count] = t;
            ++edge.count;
        }
    }
    std::vector<std::uint32_t> parent(out.triangles.size());
    std::iota(parent.begin(), parent.end(), 0u);
    const auto rootOf = [&](std::uint32_t i) {
        while (parent[i] != i) {
            parent[i] = parent[parent[i]];
            i = parent[i];
        }
        return i;
    };
    for (const auto& [key, edge] : edges) {
        if (edge.count == 2) parent[rootOf(edge.users[0])] = rootOf(edge.users[1]);
    }
    // A piece is closed when each of its edges has two of its own triangles, whatever other pieces touch it there.
    std::vector<char> open(out.triangles.size(), 0);
    for (std::uint32_t t = 0; t < out.triangles.size(); ++t) {
        for (std::size_t k = 0; k < 3; ++k) {
            const Edge& edge = edges[edgeKey(out.triangles[t][k], out.triangles[t][(k + 1) % 3])];
            int own = 0;
            for (std::uint32_t u = 0; u < std::min<std::uint32_t>(edge.count, 4); ++u) own += rootOf(edge.users[u]) == rootOf(t) ? 1 : 0;
            if (own != 2 || edge.count > 4) open[rootOf(t)] = 1;
        }
    }
    std::map<std::uint32_t, std::size_t> numberOf;
    for (std::uint32_t t = 0; t < out.triangles.size(); ++t) {
        const std::uint32_t root = rootOf(t);
        const auto [at, fresh] = numberOf.emplace(root, out.pieces.size());
        if (fresh) {
            out.pieces.emplace_back();
            out.closed.push_back(open[root] ? 0 : 1);
        }
        out.pieces[at->second].push_back(t);
    }
    return out;
}

// The corners of the convex hull of points. Empty when they lie on one plane.
std::vector<Vec3> hullCorners(const std::vector<Vec3>& points)
{
    if (points.size() < 4) return {};
    std::vector<manifold::vec3> in;
    in.reserve(points.size());
    for (const Vec3& p : points) in.emplace_back(p.x, p.y, p.z);
    const manifold::Manifold hull = manifold::Manifold::Hull(in);
    if (hull.IsEmpty() || !(hull.Volume() > kLeastVolume)) return {};
    const manifold::MeshGL64 gl = hull.GetMeshGL64();
    const std::size_t stride = static_cast<std::size_t>(gl.numProp);
    std::vector<Vec3> out;
    for (std::size_t i = 0; i + 2 < gl.vertProperties.size(); i += stride) {
        out.push_back({gl.vertProperties[i], gl.vertProperties[i + 1], gl.vertProperties[i + 2]});
    }
    return out;
}

std::vector<Float3> asShape(const std::vector<Vec3>& corners)
{
    std::vector<Float3> out;
    for (const Vec3& p : nativekit::spreadPoints(corners, kMostHullPoints)) out.push_back(nativekit::toFloat(p));
    return out;
}

Vec3 at(const Pieces& from, std::uint32_t point)
{
    const Point& p = from.points[point];
    return {p[0], p[1], p[2]};
}

// The corners of the hull of a piece when the piece is closed and convex: no corner stands past the plane of any face.
std::vector<Vec3> convexCorners(const Pieces& from, std::size_t piece, double slack)
{
    if (!from.closed[piece]) return {};
    std::vector<std::uint32_t> used;
    for (const std::uint32_t t : from.pieces[piece]) used.insert(used.end(), from.triangles[t].begin(), from.triangles[t].end());
    std::sort(used.begin(), used.end());
    used.erase(std::unique(used.begin(), used.end()), used.end());
    std::vector<Vec3> points;
    for (const std::uint32_t p : used) points.push_back(at(from, p));
    std::vector<Vec3> corners = hullCorners(points);
    // A round piece has very many corners; a spread of them is enough to tell.
    const std::vector<Vec3> probes = nativekit::spreadPoints(corners, kMostProbes);
    bool outward = true;
    bool inward = true;
    for (const std::uint32_t t : from.pieces[piece]) {
        const Vec3 a = at(from, from.triangles[t][0]);
        const Vec3 n = nativekit::triangleNormal(a, at(from, from.triangles[t][1]), at(from, from.triangles[t][2]));
        for (const Vec3& p : probes) {
            const double past = nativekit::dot(n, p - a);
            if (past > slack) outward = false;
            if (past < -slack) inward = false;
        }
        if (!outward && !inward) return {};
    }
    return corners;
}

struct Box {
    Point low{1e300, 1e300, 1e300};
    Point high{-1e300, -1e300, -1e300};
    Point facing{}; // the faces' normals added up
};

// The part of a flat polygon on one side of a plane across an axis.
std::vector<Point> clipped(const std::vector<Point>& in, std::size_t axis, double level, bool above)
{
    std::vector<Point> out;
    const auto inside = [&](const Point& p) { return above ? p[axis] >= level : p[axis] <= level; };
    for (std::size_t i = 0; i < in.size(); ++i) {
        const Point& a = in[i];
        const Point& b = in[(i + 1) % in.size()];
        if (inside(a)) out.push_back(a);
        if (inside(a) != inside(b)) {
            const double t = (level - a[axis]) / (b[axis] - a[axis]);
            Point p;
            for (std::size_t k = 0; k < 3; ++k) p[k] = a[k] + (b[k] - a[k]) * t;
            p[axis] = level;
            out.push_back(p);
        }
    }
    return out;
}

// Joins boxes that touch along an axis and have the same sides across it.
std::vector<Box> joinedAlong(std::vector<Box> boxes, std::size_t axis)
{
    const std::size_t u = (axis + 1) % 3;
    const std::size_t v = (axis + 2) % 3;
    const auto keyOf = [&](const Box& b) {
        return std::array<long long, 4>{std::llround(b.low[u] / kSameSide), std::llround(b.high[u] / kSameSide),
                                        std::llround(b.low[v] / kSameSide), std::llround(b.high[v] / kSameSide)};
    };
    std::map<std::array<long long, 4>, std::vector<Box>> rows;
    for (Box& b : boxes) rows[keyOf(b)].push_back(b);
    std::vector<Box> out;
    for (auto& [key, row] : rows) {
        std::sort(row.begin(), row.end(), [&](const Box& a, const Box& b) { return a.low[axis] < b.low[axis]; });
        Box now = row.front();
        for (std::size_t i = 1; i < row.size(); ++i) {
            if (row[i].low[axis] > now.high[axis] + kWeld) {
                out.push_back(now);
                now = row[i];
                continue;
            }
            for (std::size_t k = 0; k < 3; ++k) {
                now.low[k] = std::min(now.low[k], row[i].low[k]);
                now.high[k] = std::max(now.high[k], row[i].high[k]);
                now.facing[k] += row[i].facing[k];
            }
        }
        out.push_back(now);
    }
    return out;
}

// Boxes along the faces of triangles: the faces are cut into cells, each cell gives the box of what lies in it, and boxes
// that carry on from each other are joined.
std::vector<Box> cellBoxes(const Pieces& from, const std::vector<std::uint32_t>& triangles, double size)
{
    Point low{1e300, 1e300, 1e300};
    for (const std::uint32_t t : triangles) {
        for (const std::uint32_t p : from.triangles[t]) {
            for (std::size_t k = 0; k < 3; ++k) low[k] = std::min(low[k], from.points[p][k]);
        }
    }
    std::map<std::array<int, 3>, Box> cells;
    for (const std::uint32_t t : triangles) {
        const Corners& c = from.triangles[t];
        const std::vector<Point> whole{from.points[c[0]], from.points[c[1]], from.points[c[2]]};
        const Vec3 normal = nativekit::cross(at(from, c[1]) - at(from, c[0]), at(from, c[2]) - at(from, c[0]));
        std::array<int, 3> first{};
        std::array<int, 3> last{};
        for (std::size_t k = 0; k < 3; ++k) {
            const double lo = std::min({whole[0][k], whole[1][k], whole[2][k]}) - low[k];
            const double hi = std::max({whole[0][k], whole[1][k], whole[2][k]}) - low[k];
            first[k] = static_cast<int>(std::floor(lo / size + 1e-6));
            last[k] = std::max(first[k], static_cast<int>(std::floor(hi / size - 1e-6)));
        }
        const auto slab = [&](const std::vector<Point>& in, std::size_t axis, int cell) {
            if (first[axis] == last[axis]) return in;
            std::vector<Point> out = in;
            if (cell > first[axis]) out = clipped(out, axis, low[axis] + cell * size, true);
            if (cell < last[axis]) out = clipped(out, axis, low[axis] + (cell + 1) * size, false);
            return out;
        };
        for (int x = first[0]; x <= last[0]; ++x) {
            const std::vector<Point> inX = slab(whole, 0, x);
            if (inX.size() < 3) continue;
            for (int y = first[1]; y <= last[1]; ++y) {
                const std::vector<Point> inY = slab(inX, 1, y);
                if (inY.size() < 3) continue;
                for (int z = first[2]; z <= last[2]; ++z) {
                    const std::vector<Point> piece = slab(inY, 2, z);
                    if (piece.size() < 3) continue;
                    Box& box = cells[{x, y, z}];
                    for (const Point& p : piece) {
                        for (std::size_t k = 0; k < 3; ++k) {
                            box.low[k] = std::min(box.low[k], p[k]);
                            box.high[k] = std::max(box.high[k], p[k]);
                        }
                    }
                    box.facing[0] += normal.x;
                    box.facing[1] += normal.y;
                    box.facing[2] += normal.z;
                }
            }
        }
    }
    std::vector<Box> boxes;
    boxes.reserve(cells.size());
    for (const auto& [key, box] : cells) boxes.push_back(box);
    for (int round = 0; round < 2; ++round) {
        for (const std::size_t axis : {std::size_t(0), std::size_t(1), std::size_t(2)}) boxes = joinedAlong(std::move(boxes), axis);
    }
    return boxes;
}

// The corners of a box. A box thinner than kThinnest grows behind its faces, so an opening they line keeps its width.
std::vector<Float3> boxShape(Box box)
{
    const double size = std::sqrt(box.facing[0] * box.facing[0] + box.facing[1] * box.facing[1] + box.facing[2] * box.facing[2]);
    for (std::size_t k = 0; k < 3; ++k) {
        const double missing = kThinnest - (box.high[k] - box.low[k]);
        if (missing <= 0.0) continue;
        const double way = size > 1e-12 ? box.facing[k] / size : 0.0;
        const double behind = way > 0.3 ? 1.0 : way < -0.3 ? 0.0 : 0.5;
        box.low[k] -= missing * behind;
        box.high[k] += missing * (1.0 - behind);
    }
    std::vector<Float3> out;
    for (const double z : {box.low[2], box.high[2]}) {
        for (const double y : {box.low[1], box.high[1]}) {
            for (const double x : {box.low[0], box.high[0]}) {
                out.push_back({static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)});
            }
        }
    }
    return out;
}

// How far across a piece is, corner to corner of its box.
double sizeAcross(const Pieces& from, const std::vector<std::uint32_t>& triangles)
{
    Box box;
    for (const std::uint32_t t : triangles) {
        for (const std::uint32_t p : from.triangles[t]) {
            for (std::size_t k = 0; k < 3; ++k) {
                box.low[k] = std::min(box.low[k], from.points[p][k]);
                box.high[k] = std::max(box.high[k], from.points[p][k]);
            }
        }
    }
    return std::hypot(box.high[0] - box.low[0], box.high[1] - box.low[1], box.high[2] - box.low[2]);
}

}

std::vector<std::vector<Float3>> followShapes(const NativeMesh& mesh)
{
    const Pieces from = piecesOf(mesh);
    std::vector<std::vector<Float3>> hulls;
    std::vector<std::uint32_t> rest;
    std::vector<std::uint32_t> all;
    for (std::size_t i = 0; i < from.pieces.size(); ++i) {
        const std::vector<std::uint32_t>& piece = from.pieces[i];
        if (from.pieces.size() > 1 && sizeAcross(from, piece) < kLeastPiece) continue;
        all.insert(all.end(), piece.begin(), piece.end());
        const std::vector<Vec3> corners = convexCorners(from, i, kConvexSlack);
        if (corners.empty()) rest.insert(rest.end(), piece.begin(), piece.end());
        else hulls.push_back(asShape(corners));
    }
    // A mesh of very many small solids, such as leaves, is gathered in cells as a whole.
    if (hulls.size() > kMostShapes) {
        hulls.clear();
        rest = std::move(all);
    }
    if (rest.empty()) return hulls;
    std::vector<Box> boxes = cellBoxes(from, rest, kCell);
    for (double size = kCell * 1.5; hulls.size() + boxes.size() > kMostShapes && size <= kLargestCell; size *= 1.5) {
        boxes = cellBoxes(from, rest, size);
    }
    for (const Box& box : boxes) hulls.push_back(boxShape(box));
    return hulls;
}

std::vector<Float3> hullShape(const NativeMesh& mesh)
{
    std::vector<Vec3> points;
    points.reserve(mesh.positions.size());
    for (const Float3& p : mesh.positions) points.push_back(nativekit::toVec(p));
    return asShape(hullCorners(points));
}

bool isConvexSolid(const NativeMesh& mesh, double slack)
{
    const Pieces from = piecesOf(mesh);
    return from.pieces.size() == 1 && !convexCorners(from, 0, slack).empty();
}

}
